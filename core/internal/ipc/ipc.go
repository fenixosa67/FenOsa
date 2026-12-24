// FenOsa · 2026-12-23 · GPL-3.0

// Package ipc connects the core to the channel that FenOsa's window opened for it: a named pipe on Windows, a unix
// socket elsewhere. The core takes orders over it, maybe with more rights than its user has, so before the first byte
// it asks the system which process holds the other end.
package ipc

import (
	"errors"
	"fmt"
	"log"
	"net"
	"time"
)

// The window may need a moment to open the channel after it started the core.
const (
	attempts = 10
	pause    = 500 * time.Millisecond
)

// strangerError: the other end is not FenOsa, or the system would not say who it is. Dialling again cannot help.
type strangerError struct{ reason string }

func (e *strangerError) Error() string { return "ipc: " + e.reason }

func stranger(format string, args ...any) error {
	return &strangerError{reason: fmt.Sprintf(format, args...)}
}

// Connect dials the channel and accepts it only when the process server holds the other end.
func Connect(name string, server int) (net.Conn, error) {
	return persist(pause, func() (net.Conn, error) { return dial(name, server) })
}

func persist[T any](pause time.Duration, dial func() (T, error)) (T, error) {
	var none T
	var last error
	for attempt := 1; attempt <= attempts; attempt++ {
		if attempt > 1 {
			time.Sleep(pause)
		}
		channel, err := dial()
		if err == nil {
			return channel, nil
		}
		if _, hopeless := errors.AsType[*strangerError](err); hopeless {
			return none, err
		}
		log.Printf("IPC connect attempt %d/%d failed: %v", attempt, attempts, err)
		last = err
	}
	return none, fmt.Errorf("failed to connect to GUI socket after %d attempts: %w", attempts, last)
}
