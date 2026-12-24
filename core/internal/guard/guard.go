// FenOsa · 2026-12-23 · GPL-3.0

// Package guard is the kill switch. The window starts a second, privileged process of the core with --guard. It blocks
// every packet that neither comes from FenOsa nor goes through its Tun, for exactly as long as the window keeps the
// standard input of the process open.
package guard

import (
	"errors"
	"fmt"
)

// GID marks FenOsa's sockets on Linux and macOS. It lies outside of the range that systemd gives to containers.
const GID = 0x7448524F

// IdentityExitCode is the exit code of a core that cannot take the mark on. The window knows it.
const IdentityExitCode = 86

// The kinds of failure that the window tells apart.
const (
	codePrivilege   = "privilege"
	codeUnsupported = "unsupported"
	codeConfig      = "config"
	codeTampered    = "tampered"
	codeInternal    = "internal"
)

// wall is what blocks the traffic, on each system in its own way.
type wall interface {
	// raise puts the complete rules up in one step and returns when they hold. The warnings are for the user.
	raise(*settings) (warnings []string, err error)
	// duties are called for after raise. They end before lower is called.
	duties() []duty
	// lower takes everything away again. It is also called after a raise that failed, and may be called twice.
	lower()
}

type failure struct {
	code string
	err  error
}

func (f *failure) Error() string { return f.err.Error() }
func (f *failure) Unwrap() error { return f.err }

func fail(code, format string, args ...any) error {
	return &failure{code, fmt.Errorf(format, args...)}
}

func codeOf(err error) string {
	if known, ok := errors.AsType[*failure](err); ok {
		return known.code
	}
	return codeInternal
}
