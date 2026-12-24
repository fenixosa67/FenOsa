// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"io"
	"net"
	"sync"
)

// connections are open connections that have to end together.
type connections struct {
	mu    sync.Mutex
	open  map[net.Conn]struct{}
	ended bool
}

// add reports false when the others have ended already: nobody would close this one then.
func (c *connections) add(conn net.Conn) bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.ended {
		return false
	}
	if c.open == nil {
		c.open = make(map[net.Conn]struct{})
	}
	c.open[conn] = struct{}{}
	return true
}

func (c *connections) remove(conn net.Conn) {
	c.mu.Lock()
	defer c.mu.Unlock()
	delete(c.open, conn)
}

func (c *connections) close() {
	c.mu.Lock()
	open := c.open
	c.open, c.ended = nil, true
	c.mu.Unlock()
	for conn := range open {
		_ = conn.Close()
	}
}

// relay passes data on in both directions until both have ended.
func relay(a, b net.Conn) {
	var wait sync.WaitGroup
	wait.Go(func() { pass(a, b) })
	wait.Go(func() { pass(b, a) })
	wait.Wait()
}

// pass ends only its own direction: a client may finish its request and still wait for the answer.
func pass(from, to net.Conn) {
	_, _ = io.Copy(to, from)
	if half, ok := to.(interface{ CloseWrite() error }); ok {
		_ = half.CloseWrite()
	}
}
