// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"fmt"
	"io"
	"sync"
	"time"
)

// forwardingEnabledLine and the name after it are looked for by the window, which warns about it.
const (
	forwardingEnabledLine  = "IPv4 forwarding is enabled on the Tun egress adapter: "
	forwardingDisabledLine = "IPv4 forwarding is disabled again on the Tun egress adapter: "
)

// settleTime lets sing-tun find the new default interface first; that takes it up to a second.
const settleTime = 2 * time.Second

// forwardingWatch tells once when forwarding is on where the traffic leaves, and once when that is over.
type forwardingWatch struct {
	forwarding func() (adapter string) // the adapter that forwards, or nothing
	output     io.Writer

	mutex   sync.Mutex // guards the next two
	timer   *time.Timer
	stopped bool

	check sync.Mutex // one check at a time; guards told
	told  string
}

func startForwardingWatch(output io.Writer, forwarding func() string) *forwardingWatch {
	w := &forwardingWatch{output: output, forwarding: forwarding}
	w.mutex.Lock()
	defer w.mutex.Unlock()
	w.timer = time.AfterFunc(0, w.look)
	return w
}

// changed is called for every change of the network; several in a row lead to one look.
func (w *forwardingWatch) changed() {
	w.mutex.Lock()
	defer w.mutex.Unlock()
	if !w.stopped {
		w.timer.Reset(settleTime)
	}
}

func (w *forwardingWatch) stop() {
	w.mutex.Lock()
	defer w.mutex.Unlock()
	w.stopped = true
	w.timer.Stop()
}

func (w *forwardingWatch) isStopped() bool {
	w.mutex.Lock()
	defer w.mutex.Unlock()
	return w.stopped
}

func (w *forwardingWatch) look() {
	w.check.Lock()
	defer w.check.Unlock()
	adapter := w.forwarding()
	if adapter == w.told || w.isStopped() {
		return
	}
	line := forwardingEnabledLine + adapter
	if adapter == "" {
		line = forwardingDisabledLine + w.told
	}
	w.told = adapter
	fmt.Fprintln(w.output, line)
}
