// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"slices"
	"strconv"
	"sync"
	"time"

	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/xray"
)

// TestListener hears the results as they come.
type TestListener interface {
	// Measured says how long a server took. ms is 0 when it did not answer.
	Measured(index int32, ms int32)
	// Speed is in megabits a second; both are 0 when nothing could be measured.
	Speed(index int32, down, up float64)
}

// ServerTest measures servers independently, or uses the active exit for a single speed test.
type ServerTest struct {
	ctx     context.Context
	cancel  context.CancelFunc
	current *running
}

func NewServerTest() *ServerTest {
	ctx, cancel := context.WithCancel(context.Background())
	return &ServerTest{ctx: ctx, cancel: cancel}
}

// CurrentSpeedTest snapshots the active exit without blocking the UI during a switch.
// Disconnecting cancels this test, but cancelling the test never stops the VPN.
func (e *Engine) CurrentSpeedTest() *ServerTest {
	if !e.mu.TryLock() {
		return nil
	}
	defer e.mu.Unlock()
	if e.running == nil || e.running.ctx.Err() != nil {
		return nil
	}
	ctx, cancel := context.WithCancel(e.running.ctx)
	return &ServerTest{ctx: ctx, cancel: cancel, current: e.running}
}

// Cancel makes the test return soon.
func (t *ServerTest) Cancel() { t.cancel() }

const (
	testsAtOnce  = 20
	groupSize    = 12 // servers that share one box
	groupsAtOnce = 3  // a silent server holds up its own group alone; each instance of Xray takes memory

	// lookAround is what an observatory gets to ask its servers: enough for one that is worth having.
	lookAround = 500 * time.Millisecond

	// A blind balancer gets one short retry. It must not make the compact mobile
	// check wait through another full request deadline.
	blindRetryTimeout = 1500 * time.Millisecond
)

// quiet is the phone for a test: it asks for the networks of the phone, but the news about them are for the connection alone.
type quiet struct{ Platform }

func (quiet) WatchNetwork(bool) {}

// Latency measures the servers, a JSON list, and returns when all are done.
func (t *ServerTest) Latency(platform Platform, servers string, address string, timeoutMs int32, mozilla bool, listener TestListener) error {
	defer t.cancel()
	var all []*Server
	if err := json.Unmarshal([]byte(servers), &all); err != nil {
		return err
	}
	r := &latencyRound{t, platform, all, address, time.Duration(timeoutMs) * time.Millisecond, mozilla, listener, make(chan struct{}, testsAtOnce)}
	places := make([]int, len(all))
	for i := range places {
		places[i] = i
	}
	again := r.run(places, true)
	if len(again) > 0 && t.ctx.Err() == nil {
		retry := *r
		if retry.timeout > blindRetryTimeout {
			retry.timeout = blindRetryTimeout
		}
		retry.run(again, false)
	}
	return t.ctx.Err()
}

type latencyRound struct {
	*ServerTest
	platform Platform
	servers  []*Server
	address  string
	timeout  time.Duration
	mozilla  bool
	listener TestListener
	slots    chan struct{}
}

// run measures the servers at these places. In a subscription many servers can have an observatory that asks dozens of others over and over,
// and all of them together would hold up what is measured. Quietly they sleep. A server that is silent then may only be one whose balancer has
// chosen blindly: it is not reported yet but returned, to be asked again with its observatory at work.
func (r *latencyRound) run(places []int, quietly bool) (again []int) {
	var mu sync.Mutex
	var wait sync.WaitGroup
	groups := make(chan struct{}, groupsAtOnce)
	for group := range slices.Chunk(places, groupSize) {
		groups <- struct{}{}
		wait.Go(func() {
			defer func() { <-groups }()
			if r.ctx.Err() != nil {
				return
			}
			silent := r.group(group, quietly)
			mu.Lock()
			defer mu.Unlock()
			again = append(again, silent...)
		})
	}
	wait.Wait()
	slices.Sort(again)
	return again
}

func (r *latencyRound) group(places []int, quietly bool) (again []int) {
	servers := make([]*Server, len(places))
	for i, place := range places {
		servers[i] = r.servers[place]
	}
	bench := newBench(r.platform, servers, r.mozilla, quietly)
	defer bench.close()
	if !quietly {
		select {
		case <-r.ctx.Done():
		case <-time.After(lookAround):
		}
	}
	var mu sync.Mutex
	var wait sync.WaitGroup
	for i, place := range places {
		r.slots <- struct{}{}
		wait.Go(func() {
			defer func() { <-r.slots }()
			ms := int32(0)
			if bench.usable[i] && r.ctx.Err() == nil {
				// A mobile latency check is a single request. The old cold/warm pair
				// added a five-second tunnel-start allowance before reporting a result.
				ms, _ = milliseconds(probe.BatchURLTest(r.ctx, bench.box, []string{strconv.Itoa(i)}, r.address, 1, false, r.timeout)[0])
			}
			switch {
			case r.ctx.Err() != nil:
			case ms == 0 && bench.blind[i]:
				mu.Lock()
				defer mu.Unlock()
				again = append(again, place)
			default:
				r.listener.Measured(int32(place), ms)
			}
		})
	}
	wait.Wait()
	return again
}

// Speed loads from and to the nearest server of Speedtest through one server after the other: they share the line of the phone.
func (t *ServerTest) Speed(platform Platform, servers string, timeoutMs int32, mozilla bool, listener TestListener) error {
	defer t.cancel()
	var all []*Server
	if err := json.Unmarshal([]byte(servers), &all); err != nil {
		return err
	}
	if t.current != nil && len(all) != 1 {
		return errors.New("expected one active server")
	}
	for i, server := range all {
		if t.ctx.Err() != nil {
			break
		}
		down, up := t.speedOf(platform, server, time.Duration(timeoutMs)*time.Millisecond, mozilla)
		if t.ctx.Err() == nil {
			listener.Speed(int32(i), down, up)
		}
	}
	return t.ctx.Err()
}

func (t *ServerTest) speedOf(platform Platform, server *Server, timeout time.Duration, mozilla bool) (down, up float64) {
	box, tag := t.current, proxyTag
	if box == nil {
		bench := newBench(platform, []*Server{server}, mozilla, false)
		defer bench.close()
		if !bench.usable[0] {
			return 0, 0
		}
		box, tag = bench.box, "0"
	}
	results := probe.BatchSpeedTest(t.ctx, box, []string{tag}, true, true, false, "", timeout)
	if len(results) == 0 {
		return 0, 0
	}
	return megabits(results[0].DlSpeed), megabits(results[0].UlSpeed)
}

// SpeedSample returns the ongoing transfer in Mbps. Android runs one batch at a time.
func (t *ServerTest) SpeedSample() string {
	sample, running := probe.SpTQuerier.Result()
	if !running || t.ctx.Err() != nil {
		return ""
	}
	return fmt.Sprintf("[%f,%f]", megabits(sample.DlSpeed), megabits(sample.UlSpeed))
}

// megabits reads what the test writes, for instance "12.34Mbps".
func megabits(text string) float64 {
	var value float64
	var unit string
	if _, err := fmt.Sscanf(text, "%f%s", &value, &unit); err != nil {
		return 0
	}
	switch unit {
	case "Gbps":
		return value * 1000
	case "Mbps":
		return value
	case "Kbps":
		return value / 1000
	case "bps":
		return value / 1e6
	}
	return 0
}

// bench runs servers side by side for a test. The tag of each in the box is its place.
type bench struct {
	box    *running // nil if it does not start; then no server is usable
	xray   *xray.Probes
	usable []bool
	blind  []bool // its observatory sleeps
}

func (b *bench) close() {
	if b.box != nil {
		b.box.close()
	}
	b.xray.Close()
}

// startXray returns the ways into the servers that need Xray. With quietly their observatories sleep.
func (b *bench) startXray(servers []*Server, quietly bool) []*bridge {
	ways, err := newBridges(len(servers))
	if err != nil {
		ways = make([]*bridge, len(servers))
	}
	var configs []string
	var places []int
	for i, server := range servers {
		if ways[i] == nil || server == nil || len(server.Xray) == 0 {
			continue
		}
		if config, err := xrayConfig(server, ways[i], 0); err != nil {
			ways[i] = nil
		} else {
			configs, places = append(configs, config), append(places, i)
		}
	}
	var problems []error
	b.xray, problems = xray.StartProbes(configs, nil, quietly)
	for n, problem := range problems {
		if problem != nil {
			ways[places[n]] = nil
		}
	}
	for n := range b.xray.Asleep() {
		b.blind[places[n]] = true
	}
	return ways
}

func newBench(platform Platform, servers []*Server, mozilla, quietly bool) *bench {
	if platform != nil {
		platform = quiet{platform}
	}
	b := &bench{usable: make([]bool, len(servers)), blind: make([]bool, len(servers))}
	ways := b.startXray(servers, quietly)
	var outbounds, endpoints []object
	for i, server := range servers {
		if server != nil && len(server.Xray) > 0 && ways[i] == nil {
			continue
		}
		outbound, endpoint, err := way(server, strconv.Itoa(i), ways[i])
		if err != nil || checkWay(outbound, endpoint) != nil {
			continue
		}
		b.usable[i] = true
		if outbound != nil {
			outbounds = append(outbounds, outbound)
		} else {
			endpoints = append(endpoints, endpoint)
		}
	}
	config := object{
		"log":       object{"disabled": true},
		"dns":       object{"servers": []object{{"type": "local", "tag": directDNS}}, "strategy": "prefer_ipv4"},
		"outbounds": append(outbounds, object{"type": "direct", "tag": directTag}),
		"endpoints": endpoints,
		// The app itself is never inside the tunnel, so nothing has to be kept out of it here.
		"route": object{"final": directTag, "default_domain_resolver": object{"server": directDNS}},
	}
	if mozilla {
		config["certificate"] = object{"store": "mozilla"}
	}
	box, err := (&Engine{platform: platform}).create(string(mustJSON(config)), nil, nil, 0)
	if err != nil {
		clear(b.usable)
		clear(b.blind)
		return b
	}
	b.box = box
	return b
}

// checkWay keeps one broken server from spoiling the test of the others.
func checkWay(outbound, endpoint object) error {
	config := object{"dns": object{"servers": []object{{"type": "local", "tag": directDNS}}}}
	switch {
	case outbound != nil:
		config["outbounds"] = []object{outbound}
	case endpoint != nil:
		config["endpoints"] = []object{endpoint}
	default:
		return errors.New("nothing to check")
	}
	config["route"] = object{"default_domain_resolver": object{"server": directDNS}}
	return checkConfig(mustJSON(config))
}
