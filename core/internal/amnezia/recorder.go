// FenOsa · 2026-12-23 · GPL-3.0

package amnezia

import (
	"bytes"
	"net"
	"sync"
	"time"
)

// recorder is a socket that keeps the first datagrams written to it and never receives any.
type recorder struct {
	// written holds a signal after a new datagram, full is closed when no more are kept.
	written chan struct{}
	full    chan struct{}

	mu        sync.Mutex
	datagrams [][]byte
	limit     int

	closed    chan struct{}
	closeOnce sync.Once
}

func newRecorder(limit int) *recorder {
	return &recorder{
		written: make(chan struct{}, 1),
		full:    make(chan struct{}),
		closed:  make(chan struct{}),
		limit:   limit,
	}
}

func (r *recorder) recorded() [][]byte {
	r.mu.Lock()
	defer r.mu.Unlock()
	return r.datagrams[:len(r.datagrams):len(r.datagrams)]
}

func (r *recorder) WriteTo(p []byte, _ net.Addr) (int, error) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if len(r.datagrams) == r.limit {
		return len(p), nil
	}
	r.datagrams = append(r.datagrams, bytes.Clone(p))
	if len(r.datagrams) == r.limit {
		close(r.full)
	}
	select {
	case r.written <- struct{}{}:
	default:
	}
	return len(p), nil
}

func (r *recorder) ReadFrom([]byte) (int, net.Addr, error) {
	<-r.closed
	return 0, nil, net.ErrClosed
}

func (r *recorder) Close() error {
	r.closeOnce.Do(func() { close(r.closed) })
	return nil
}

func (r *recorder) LocalAddr() net.Addr { return &net.UDPAddr{IP: net.IPv4zero} }

func (r *recorder) SetDeadline(t time.Time) error { return r.SetReadDeadline(t) }

// SetReadDeadline ends the reads for good: QUIC sets a deadline only to get its reader back when it closes, and a
// recorder is used once.
func (r *recorder) SetReadDeadline(t time.Time) error {
	if !t.IsZero() {
		return r.Close()
	}
	return nil
}

func (r *recorder) SetWriteDeadline(time.Time) error { return nil }
