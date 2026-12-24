// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"errors"
	"fmt"
	"log"
	"net"
	"sync"
	"time"

	"github.com/xtls/xray-core/core"
)

const (
	maxSweepInterval = 15 * time.Second
	minSweepInterval = 2 * time.Second

	startAttempts = 3
	// The connections that waited for a failed start get its error. Each of them would try the same start again otherwise.
	startPause = time.Second
)

var errGateClosed = errors.New("xray gate: closed")

// FailureLog gets the reason when a gate drops its connections. A host whose log has levels can put it at its error level.
var FailureLog = func(message string) { log.Println(message) }

// Gate listens on the inbound ports of a config and starts the instance behind them when a connection comes. The ports
// stay open while there is no instance.
//
// It carries TCP only. UDP over SOCKS5 needs a TCP connection next to it, and that one goes through the gate and keeps
// the instance alive.
type Gate struct {
	layout    *layout
	idle      time.Duration // 0: the instance stays once it runs
	prepare   Prepare
	listeners listeners
	closing   chan struct{}
	accepted  connections

	mu       sync.Mutex // held during a start, so that everybody waits for the same one
	closed   bool
	run      *run // nil while there is no instance
	failure  error
	failedAt time.Time

	usage usage
}

// run is one life of the instance with the connections that it carries.
type run struct {
	instance *core.Instance
	targets  []address // one per inbound
	carried  connections
}

func (r *run) close() {
	r.carried.close()
	_ = r.instance.Close()
}

// newGate leaves the instance cold. prepare has to do for every instance what a resident one would get.
func newGate(config string, idle time.Duration, prepare Prepare) (*Gate, error) {
	layout, err := parseLayout(config)
	if err != nil {
		return nil, err
	}
	rendered, err := layout.render(layout.addresses)
	if err != nil {
		return nil, err
	}
	if err = CheckXrayConfig(rendered); err != nil {
		return nil, err
	}
	// Before any port is drawn for an instance: the draw could give away one of these.
	opened, err := listenOn(layout.addresses)
	if err != nil {
		return nil, err
	}
	g := &Gate{layout: layout, idle: idle, prepare: prepare, listeners: opened, closing: make(chan struct{})}
	g.usage.touch()
	for inbound, listener := range opened {
		go g.accept(listener, inbound)
	}
	if idle > 0 {
		go g.sweep()
	}
	return g, nil
}

// Instance returns nil while the gate has none.
func (g *Gate) Instance() *core.Instance {
	g.mu.Lock()
	defer g.mu.Unlock()
	if g.run == nil {
		return nil
	}
	return g.run.instance
}

func (g *Gate) Close() {
	g.mu.Lock()
	if g.closed {
		g.mu.Unlock()
		return
	}
	g.closed = true
	last := g.take()
	g.mu.Unlock()

	close(g.closing)
	g.listeners.close()
	g.accepted.close()
	if last != nil {
		last.close()
	}
}

// Recycle ends the instance and its connections; the next connection starts a new one. After a change of the network
// the instance would hold on to its pooled connections (XHTTP, gRPC, mux) until their health checks give up.
func (g *Gate) Recycle() {
	g.mu.Lock()
	old := g.take()
	g.mu.Unlock()
	if old == nil {
		return
	}
	old.carried.close()
	log.Println("Xray gate: retired the instance, the next connection starts a fresh one")
	old.close()
}

// take leaves the gate without an instance. The caller holds mu, and closes the run after it lets go of mu.
func (g *Gate) take() *run {
	taken := g.run
	g.run = nil
	return taken
}

func (g *Gate) accept(listener net.Listener, inbound int) {
	for {
		conn, err := listener.Accept()
		if err != nil {
			return
		}
		go g.carry(conn, inbound)
	}
}

func (g *Gate) carry(client net.Conn, inbound int) {
	defer client.Close()
	if !g.accepted.add(client) {
		return
	}
	defer g.accepted.remove(client)
	// From here on, not from the moment the instance is up: the sweeper must not take it in between.
	defer g.usage.begin()()

	run, err := g.current()
	if err != nil || !run.carried.add(client) {
		return
	}
	defer run.carried.remove(client)
	server, err := net.Dial("tcp", run.targets[inbound].String())
	if err != nil {
		log.Println("Xray gate: failed to reach the instance:", err)
		return
	}
	defer server.Close()
	if !run.carried.add(server) {
		return
	}
	defer run.carried.remove(server)
	relay(client, server)
}

// current starts the instance if there is none.
func (g *Gate) current() (*run, error) {
	g.mu.Lock()
	defer g.mu.Unlock()
	switch {
	case g.closed:
		return nil, errGateClosed
	case g.run != nil:
		return g.run, nil
	case g.failure != nil && time.Since(g.failedAt) < startPause:
		return nil, g.failure
	}
	g.run, g.failure = g.start()
	if g.failure != nil {
		g.failedAt = time.Now()
		FailureLog(fmt.Sprintf("Xray gate: cannot start the instance behind %s, dropping its connections: %v", g.name(), g.failure))
		return nil, g.failure
	}
	log.Println("Xray gate: started the instance on demand")
	return g.run, nil
}

// start tries again when somebody took a port that was meant for the instance.
func (g *Gate) start() (*run, error) {
	for attempt := 1; ; attempt++ {
		// Only the first attempt relies on shared ports, in case the kernel does not share them after all.
		r, err := g.startOnce(listenersSharePorts && attempt == 1)
		if err == nil || !isPortTaken(err) {
			return r, err
		}
		log.Printf("Xray gate: an internal port was taken during start (attempt %d of %d): %v", attempt, startAttempts, err)
		if attempt == startAttempts {
			return nil, err
		}
	}
}

// startOnce takes new ports each time: those of an earlier instance were free for anybody in the meantime.
func (g *Gate) startOnce(share bool) (*run, error) {
	reserved, targets, err := reserve(g.layout.addresses)
	if err != nil {
		return nil, err
	}
	defer reserved.close()
	config, err := g.layout.render(targets)
	if err != nil {
		return nil, err
	}
	instance, err := create(config, g.prepare)
	if err != nil {
		return nil, err
	}
	if !share {
		reserved.close()
	}
	if instance, err = started(instance); err != nil {
		return nil, err
	}
	return &run{instance: instance, targets: targets}, nil
}

func (g *Gate) name() string {
	name := g.listeners[0].Addr().String()
	if others := len(g.listeners) - 1; others > 0 {
		name = fmt.Sprintf("%s and %d more ports", name, others)
	}
	return name
}

// sweep ends an instance that nobody has used for a while.
func (g *Gate) sweep() {
	ticker := time.NewTicker(sweepInterval(g.idle))
	defer ticker.Stop()
	for {
		select {
		case <-g.closing:
			return
		case <-ticker.C:
			if unused := g.takeUnused(); unused != nil {
				log.Println("Xray gate: the instance went idle, shutting it down")
				unused.close()
			}
		}
	}
}

// takeUnused looks under mu, so a new connection either counts already or finds no instance and starts one.
func (g *Gate) takeUnused() *run {
	if !g.usage.over(g.idle) {
		return nil // without waiting for a start
	}
	g.mu.Lock()
	defer g.mu.Unlock()
	if !g.usage.over(g.idle) {
		return nil
	}
	return g.take()
}

func sweepInterval(idle time.Duration) time.Duration {
	if idle <= 0 {
		return maxSweepInterval
	}
	return min(max(idle/2, minSweepInterval), maxSweepInterval)
}

// usage knows how many connections there are and when the last one came or went.
type usage struct {
	mu     sync.Mutex
	active int
	last   time.Time
}

func (u *usage) touch() { u.change(0) }

// begin counts a connection until the returned function is called.
func (u *usage) begin() (end func()) {
	u.change(1)
	return func() { u.change(-1) }
}

func (u *usage) change(by int) {
	u.mu.Lock()
	defer u.mu.Unlock()
	u.active += by
	u.last = time.Now()
}

func (u *usage) over(idle time.Duration) bool {
	u.mu.Lock()
	defer u.mu.Unlock()
	return u.active == 0 && time.Since(u.last) >= idle
}
