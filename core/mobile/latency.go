// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"sync"
	"time"

	"FenOsaCore/internal/probe"
)

// TestListener hears the results as they come.
type TestListener interface {
	// Measured says how long a server took. ms is 0 when it did not answer.
	Measured(index int32, ms int32)
	// Speed is in megabits a second; both are 0 when nothing could be measured.
	Speed(index int32, down, up float64)
}

// ServerTest measures servers without a tunnel. It works beside a running connection.
type ServerTest struct {
	ctx    context.Context
	cancel context.CancelFunc
}

func NewServerTest() *ServerTest {
	ctx, cancel := context.WithCancel(context.Background())
	return &ServerTest{ctx, cancel}
}

// Cancel makes the test return soon.
func (t *ServerTest) Cancel() { t.cancel() }

const (
	testsAtOnce = 12
	groupSize   = 24 // servers that share one box: each instance of Xray takes memory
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
	timeout := time.Duration(timeoutMs) * time.Millisecond
	for from := 0; from < len(all) && t.ctx.Err() == nil; from += groupSize {
		t.latencyOf(platform, all[from:min(from+groupSize, len(all))], from, address, timeout, mozilla, listener)
	}
	return t.ctx.Err()
}

func (t *ServerTest) latencyOf(platform Platform, servers []*Server, from int, address string, timeout time.Duration, mozilla bool, listener TestListener) {
	box, usable, end := testBox(platform, servers, mozilla)
	defer end()
	slots := make(chan struct{}, testsAtOnce)
	var wait sync.WaitGroup
	for i := range servers {
		if !usable[i] {
			listener.Measured(int32(from+i), 0)
			continue
		}
		slots <- struct{}{}
		wait.Go(func() {
			defer func() { <-slots }()
			ms := int32(0)
			if t.ctx.Err() == nil {
				results := probe.BatchURLTest(t.ctx, box, []string{strconv.Itoa(i)}, address, 1, true, timeout)
				ms, _ = milliseconds(results[0])
			}
			if t.ctx.Err() == nil {
				listener.Measured(int32(from+i), ms)
			}
		})
	}
	wait.Wait()
}

// Speed loads from and to the nearest server of Speedtest through one server after the other: they share the line of the phone.
func (t *ServerTest) Speed(platform Platform, servers string, timeoutMs int32, mozilla bool, listener TestListener) error {
	defer t.cancel()
	var all []*Server
	if err := json.Unmarshal([]byte(servers), &all); err != nil {
		return err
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
	box, usable, end := testBox(platform, []*Server{server}, mozilla)
	defer end()
	if !usable[0] {
		return 0, 0
	}
	results := probe.BatchSpeedTest(t.ctx, box, []string{"0"}, true, true, false, "", timeout)
	if len(results) == 0 {
		return 0, 0
	}
	return megabits(results[0].DlSpeed), megabits(results[0].UlSpeed)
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

// testBox runs the servers side by side. The tag of each is its place. No server is usable if the box does not start.
func testBox(platform Platform, servers []*Server, mozilla bool) (box *running, usable []bool, end func()) {
	if platform != nil {
		platform = quiet{platform}
	}
	var outbounds, endpoints []object
	var closers []func()
	usable = make([]bool, len(servers))
	end = func() {
		for _, stop := range closers {
			stop()
		}
	}
	for i, server := range servers {
		var in *bridge
		if server != nil && len(server.Xray) > 0 {
			var stop func()
			var err error
			if in, stop, err = startXray(server); err != nil {
				continue
			}
			closers = append(closers, stop)
		}
		outbound, endpoint, err := way(server, strconv.Itoa(i), in)
		if err != nil || checkWay(outbound, endpoint) != nil {
			continue
		}
		usable[i] = true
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
	box, err := (&Engine{platform: platform}).create(string(mustJSON(config)), nil, nil)
	if err != nil {
		return nil, make([]bool, len(servers)), end
	}
	closers = append(closers, box.close)
	return box, usable, end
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
