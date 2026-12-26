// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"fmt"
	"sync"
	"time"

	"github.com/Mahdi-zarei/speedtest-go/speedtest"
)

const (
	serverSearchTimeout = 8 * time.Second
	sampleInterval      = 100 * time.Millisecond
	speedConnections    = 8
)

// SpTQuerier shows the speed test that runs now.
var SpTQuerier speedometer

// SpeedTestResult is the outcome for one exit. The bytes are counted as traffic of its profile.
type SpeedTestResult struct {
	Tag           string
	DlSpeed       string
	UlSpeed       string
	Latency       int32
	ServerName    string
	ServerCountry string
	Error         error
	Cancelled     bool
	DlBytes       int64
	UlBytes       int64
}

type speedometer struct {
	mu      sync.Mutex
	running bool
	shown   SpeedTestResult
}

// Result returns the latest sample, and whether a transfer is running.
func (s *speedometer) Result() (SpeedTestResult, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.shown, s.running
}

func (s *speedometer) show(result *SpeedTestResult) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.shown = *result
}

func (s *speedometer) turn(on bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if on {
		s.shown = SpeedTestResult{}
	}
	s.running = on
}

// BatchSpeedTest measures one exit after the other, because they share the line of this device. With simpleDL it
// loads simpleAddr, and otherwise from and to the nearest server of Speedtest. A cancelled batch returns no results for
// the exits it did not come to.
func BatchSpeedTest(ctx context.Context, box Box, tags []string, testDl, testUl, simpleDL bool, simpleAddr string, timeout time.Duration) []*SpeedTestResult {
	if timeout <= 0 {
		timeout = defaultRequestTimeout
	}
	measure := func(exit *exit, result *SpeedTestResult) error {
		return exchange(ctx, exit, result, testDl, testUl, timeout)
	}
	if simpleDL {
		measure = func(exit *exit, result *SpeedTestResult) error {
			return download(ctx, exit, result, simpleAddr, timeout)
		}
	}
	var results []*SpeedTestResult
	for _, tag := range tags {
		if ctx.Err() != nil {
			break
		}
		result := &SpeedTestResult{Tag: tag}
		results = append(results, result)
		exit, err := newExit(box, tag)
		if err != nil {
			result.Error = err
			continue
		}
		result.finish(ctx, "speedtest", measure(exit, result))
		if !testDl && !simpleDL {
			result.DlSpeed = ""
		}
		if !testUl {
			result.UlSpeed = ""
		}
	}
	return results
}

// finish notes how the test ended. The window ignores what a cancelled test has measured.
func (r *SpeedTestResult) finish(ctx context.Context, test string, err error) {
	switch {
	case err == nil:
	case ctx.Err() != nil || errors.Is(err, context.Canceled):
		r.Cancelled, r.Error = true, nil
	default:
		r.Error = err
		fmt.Printf("Failed to %s with err: %v\n", test, err)
	}
}

func (r *SpeedTestResult) at(server *speedtest.Server) {
	r.ServerName, r.ServerCountry = server.Name, server.Country
}

// nearestServer also returns the function that ends the connections of the test: the server keeps using them.
func nearestServer(ctx context.Context, exit *exit) (*speedtest.Server, func(), error) {
	dialer := exit.connectPlain()
	server, err := searchServer(ctx, dialer)
	if err != nil {
		dialer.close()
		return nil, nil, err
	}
	return server, dialer.close, nil
}

func searchServer(ctx context.Context, dialer *dialer) (*speedtest.Server, error) {
	ctx, cancel := context.WithTimeout(ctx, serverSearchTimeout)
	defer cancel()
	client := speedtest.New(speedtest.WithUserConfig(&speedtest.UserConfig{
		DialContextFunc: dialer.DialContext,
		PingMode:        speedtest.HTTP,
		MaxConnections:  speedConnections,
	}))
	servers, err := client.FetchServerListContext(ctx)
	if err != nil {
		return nil, err
	}
	nearest, err := servers.FindServer(nil)
	if err != nil {
		return nil, err
	}
	if len(nearest) == 0 {
		return nil, errors.New("no server found for speedTest")
	}
	return nearest[0], nil
}

// observe shows samples of a transfer until it is over. When ctx ends first, it does not wait: closing the connections
// is what ends the transfer then.
func observe(ctx context.Context, result *SpeedTestResult, transfer func() error, sample func(final bool)) error {
	SpTQuerier.turn(true)
	defer SpTQuerier.turn(false)
	over := make(chan error, 1)
	go func() { over <- transfer() }()
	ticker := time.NewTicker(sampleInterval)
	defer ticker.Stop()
	for {
		select {
		case err := <-over:
			sample(true)
			result.Error = err
			SpTQuerier.show(result)
			return err
		case <-ctx.Done():
			return ctx.Err()
		case <-ticker.C:
			sample(false)
			SpTQuerier.show(result)
		}
	}
}
