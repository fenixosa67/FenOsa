// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"io"
	"net/http"
	"time"
)

// drainLimit is how much of an answer is read. The connection can serve a second request only after the whole answer
// has been read.
const drainLimit = 64 << 10

// URLReporter holds the results of BatchURLTest that the window has not fetched.
var URLReporter inbox[URLTestResult]

// URLTestResult says how long an exit took to answer.
type URLTestResult struct {
	Duration time.Duration
	Tag      string
	Error    error
	Started  time.Time
	Finished time.Time
}

// BatchURLTest measures how long each exit takes to answer a request for url. With twice it asks two times and takes
// the better one.
func BatchURLTest(ctx context.Context, box Box, tags []string, url string, concurrency int, twice bool, timeout time.Duration) []*URLTestResult {
	test := urlTest{url, twice, timeout}
	if timeout <= 0 {
		test.timeout = defaultRequestTimeout
	}
	results := batch[URLTestResult]{
		run: test.run,
		fail: func(tag string, err error) *URLTestResult {
			now := time.Now()
			return &URLTestResult{Tag: tag, Error: err, Started: now, Finished: now}
		},
		publish: URLReporter.put,
	}.start(ctx, box, tags, concurrencyOf(concurrency))
	URLReporter.drop(results)
	return results
}

type urlTest struct {
	url     string
	twice   bool
	timeout time.Duration
}

func (t urlTest) run(ctx context.Context, exit *exit) *URLTestResult {
	result := &URLTestResult{Tag: exit.tag, Started: time.Now()}
	result.Duration, result.Error = t.measure(ctx, exit)
	result.Finished = time.Now()
	return result
}

func (t urlTest) measure(ctx context.Context, exit *exit) (time.Duration, error) {
	if err := exit.awaitTunnels(ctx); err != nil {
		return 0, err
	}
	dialer, disconnect := exit.connect(ctx)
	defer disconnect()
	client := dialer.client()
	client.CheckRedirect = func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }

	first, later := exit.timeouts(t.twice, t.timeout)
	took, err := timeRequest(ctx, client, t.url, first, t.twice)
	if err != nil {
		return 0, err
	}
	if t.twice {
		if again, err := timeRequest(ctx, client, t.url, later, false); err == nil {
			took = min(took, again)
		}
	}
	return took, nil
}

func timeRequest(ctx context.Context, client *http.Client, url string, timeout time.Duration, reuse bool) (time.Duration, error) {
	ctx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()
	begin := time.Now()
	request, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return 0, err
	}
	response, err := client.Do(request)
	if err != nil {
		return 0, err
	}
	defer response.Body.Close()
	took := time.Since(begin)
	if reuse {
		_, _ = io.CopyN(io.Discard, response.Body, drainLimit)
	}
	return took, nil
}
