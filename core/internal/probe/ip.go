// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/netip"
	"time"
)

const ipAnswerLimit = 64 << 10

// IPReporter holds the results of BatchIPTest that the window has not fetched.
var IPReporter inbox[IPTestResult]

// IPInfo is the address that the internet sees behind an exit.
type IPInfo struct {
	IP          string
	CountryCode string
}

// IPTestResult is the outcome for one exit.
type IPTestResult struct {
	Result IPInfo
	Tag    string
	Error  error
}

// BatchIPTest looks up the address and the country of each exit. provider is a service of the window's setting
// exit_lookup_provider; with any other value several are asked. cold says that the box has just started.
func BatchIPTest(ctx context.Context, box Box, tags []string, concurrency int, cold bool, timeout time.Duration, provider string) []*IPTestResult {
	if timeout <= 0 {
		timeout = defaultRequestTimeout
	}
	services := ipServicesFor(provider)
	results := batch[IPTestResult]{
		run: func(ctx context.Context, exit *exit) *IPTestResult {
			info, err := lookUpExit(ctx, exit, services, cold, timeout)
			return &IPTestResult{Result: info, Tag: exit.tag, Error: err}
		},
		fail:    func(tag string, err error) *IPTestResult { return &IPTestResult{Tag: tag, Error: err} },
		publish: IPReporter.put,
	}.start(ctx, box, tags, concurrencyOf(concurrency))
	IPReporter.drop(results)
	return results
}

func lookUpExit(ctx context.Context, exit *exit, services []ipService, cold bool, timeout time.Duration) (IPInfo, error) {
	if err := exit.awaitTunnels(ctx); err != nil {
		return IPInfo{}, err
	}
	dialer, disconnect := exit.connect(ctx)
	defer disconnect()
	first, later := exit.timeouts(cold, timeout)
	return askInTurn(ctx, dialer.client(), services, first, later)
}

// noAnswer marks an error of the way to a service. The others would fail in the same way.
type noAnswer struct{ error }

func (e noAnswer) Unwrap() error { return e.error }

// askInTurn goes on to the next service only if the last one has answered, but not with an address.
func askInTurn(ctx context.Context, client *http.Client, services []ipService, first, later time.Duration) (IPInfo, error) {
	var failure error
	timeout := first
	for _, service := range services {
		info, err := service.ask(ctx, client, timeout)
		if err == nil {
			return info, nil
		}
		failure = err
		if len(services) > 1 {
			failure = fmt.Errorf("%s: %w", service.id, err)
		}
		if _, silent := errors.AsType[noAnswer](err); silent || ctx.Err() != nil {
			break
		}
		timeout = later
	}
	return IPInfo{}, failure
}

func (s ipService) ask(ctx context.Context, client *http.Client, timeout time.Duration) (IPInfo, error) {
	ctx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()
	request, err := http.NewRequestWithContext(ctx, http.MethodGet, s.url, nil)
	if err != nil {
		return IPInfo{}, noAnswer{err}
	}
	request.Header.Set("Accept", "application/json, text/plain, */*")
	response, err := client.Do(request)
	if err != nil {
		return IPInfo{}, noAnswer{err}
	}
	defer response.Body.Close()
	body, err := io.ReadAll(io.LimitReader(response.Body, ipAnswerLimit))
	if err != nil {
		return IPInfo{}, err
	}
	return s.read(response.StatusCode, body)
}

func (s ipService) read(status int, body []byte) (IPInfo, error) {
	ip, country, err := s.parse(body)
	if err != nil {
		if status != http.StatusOK {
			err = fmt.Errorf("HTTP %d: %w", status, err)
		}
		return IPInfo{}, err
	}
	address, err := netip.ParseAddr(ip)
	if err != nil {
		if status != http.StatusOK {
			return IPInfo{}, fmt.Errorf("HTTP %d", status)
		}
		return IPInfo{}, errors.New("no IP in the answer")
	}
	return IPInfo{IP: address.Unmap().String(), CountryCode: normalizeRegion(country)}, nil
}
