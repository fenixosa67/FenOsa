// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"fmt"
	"io"
	"net/http"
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

	var directions []func(context.Context) error
	if testDl {
		directions = append(directions, server.DownloadTestContext)
	}
	if testUl {
		directions = append(directions, server.UploadTestContext)
	}
	transfer := func() error {
		for _, direction := range directions {
			if err := limited(ctx, timeout, direction); err != nil && !errors.Is(err, context.Canceled) {
				return err
			}
		}
		return nil
	}
	return observe(ctx, result, transfer, func(final bool) {
		down, up := server.Context.GetEWMADownloadRate(), server.Context.GetEWMAUploadRate()
		if final {
			down, up = float64(server.DLSpeed), float64(server.ULSpeed)
		}
		result.DlSpeed, result.UlSpeed = speedText(down), speedText(up)
		result.DlBytes, result.UlBytes = server.Context.GetTotalDownload(), server.Context.GetTotalUpload()
		result.Latency = int32(server.Latency.Milliseconds())
	})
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
