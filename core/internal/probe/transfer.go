// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"io"
	"net/http"
	"sync"
	"sync/atomic"
	"time"
)

// download loads one address and measures its bytes.
func download(ctx context.Context, exit *exit, result *SpeedTestResult, address string, timeout time.Duration) error {
	result.ServerName, result.ServerCountry = "N/A", "N/A"
	request, err := http.NewRequestWithContext(ctx, http.MethodGet, address, nil)
	if err != nil {
		return err
	}
	dialer := exit.connectPlain()
	defer dialer.close()
	client := dialer.client()
	client.Timeout = timeout

	var loaded meter
	load := func() error {
		begin := time.Now()
		response, err := client.Do(request)
		if err != nil {
			return err
		}
		defer response.Body.Close()
		if response.StatusCode < 200 || response.StatusCode >= 300 {
			return fmt.Errorf("download: HTTP %d", response.StatusCode)
		}
		loaded.start(time.Since(begin))
		_, _ = io.Copy(&loaded, response.Body) // timeout ends most downloads, and that is not a failure
		return nil
	}
	return observe(ctx, result, load, func(bool) {
		result.DlBytes = loaded.bytes.Load()
		if answer := loaded.answer.Load(); answer != nil {
			result.Latency = int32(answer.latency.Milliseconds())
			result.DlSpeed = speedText(perSecond(result.DlBytes, time.Since(answer.at)))
		}
	})
}

// meter counts bytes while another goroutine looks at it.
type meter struct {
	bytes  atomic.Int64
	answer atomic.Pointer[answered]
}

type answered struct {
	at      time.Time
	latency time.Duration
}

func (m *meter) start(latency time.Duration) {
	m.answer.Store(&answered{time.Now(), latency})
}

func (m *meter) Write(data []byte) (int, error) {
	m.bytes.Add(int64(len(data)))
	return len(data), nil
}

// exchange loads from the nearest test server, then to it.
func exchange(ctx context.Context, exit *exit, result *SpeedTestResult, testDl, testUl bool, timeout time.Duration) error {
	server, disconnect, err := nearestServer(ctx, exit)
	if err != nil {
		return err
	}
	defer disconnect()
	result.at(server)

	// The Speedtest upload reader counts bytes as soon as the local socket
	// accepts them. On buffered tunnels that can be the entire warm-up burst.
	// Only count finished POSTs, using the same exit as the download.
	var uploaded meter
	transfer := func() error {
		if testDl {
			if err := limited(ctx, timeout, server.DownloadTestContext); err != nil && !errors.Is(err, context.Canceled) {
				return err
			}
		}
		if testUl && ctx.Err() == nil {
			dialer := exit.connectPlain()
			defer dialer.close()
			return verifiedUpload(ctx, dialer.client(), server.URL, timeout, &uploaded)
		}
		return ctx.Err()
	}
	return observe(ctx, result, transfer, func(final bool) {
		down := server.Context.GetEWMADownloadRate()
		if final {
			down = float64(server.DLSpeed)
		}
		result.DlSpeed = speedText(down)
		result.DlBytes, result.UlBytes = server.Context.GetTotalDownload(), uploaded.bytes.Load()
		if start := uploaded.answer.Load(); start != nil && result.UlBytes > 0 {
			result.UlSpeed = speedText(perSecond(result.UlBytes, time.Since(start.at)))
		}
		result.Latency = int32(server.Latency.Milliseconds())
	})
}

// Start with small requests so slow links can complete at least one.
// Grow the body on faster links to amortise the round trip.
func verifiedUpload(ctx context.Context, client *http.Client, address string, timeout time.Duration, sent *meter) error {
	window, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()
	client.CheckRedirect = func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }
	body := make([]byte, 1<<20)
	var workers sync.WaitGroup
	sent.start(0)
	for range speedConnections {
		workers.Go(func() {
			size := 128 << 10
			for window.Err() == nil {
				begin := time.Now()
				reader := bytes.NewReader(body[:size])
				req, err := http.NewRequestWithContext(window, http.MethodPost, address, reader)
				if err != nil {
					return
				}
				req.Header.Set("Content-Type", "application/octet-stream")
				resp, err := client.Do(req)
				if err != nil {
					return
				}
				_, err = io.Copy(io.Discard, resp.Body)
				resp.Body.Close()
				if err != nil || resp.StatusCode < 200 || resp.StatusCode >= 300 {
					return
				}
				sent.bytes.Add(int64(size))
				if time.Since(begin) < 400*time.Millisecond && size < len(body) {
					size *= 2
				}
			}
		})
	}
	workers.Wait()
	if ctx.Err() != nil {
		return ctx.Err()
	}
	if sent.bytes.Load() == 0 {
		return errors.New("no completed uploads")
	}
	return nil
}

func limited(ctx context.Context, timeout time.Duration, run func(context.Context) error) error {
	ctx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()
	return run(ctx)
}

func perSecond(bytes int64, elapsed time.Duration) float64 {
	if elapsed <= 0 {
		return 0
	}
	return float64(bytes) / elapsed.Seconds()
}

// speedText writes bytes per second as bits per second. speedtest-go says -1 for a direction that it could not measure.
func speedText(bytes float64) string {
	if bytes < 0 {
		return "N/A"
	}
	bits := bytes * 8
	switch {
	case bits >= 1e9:
		return fmt.Sprintf("%.2fGbps", bits/1e9)
	case bits >= 1e6:
		return fmt.Sprintf("%.2fMbps", bits/1e6)
	}
	return fmt.Sprintf("%.2fKbps", bits/1e3)
}
