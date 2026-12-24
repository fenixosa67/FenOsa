// FenOsa · 2026-12-23 · GPL-3.0

//go:build !windows

package elevation

import "log"

// Requested is false: elsewhere the core gets its rights by other means.
func Requested() bool { return false }

func RunStub(Mode) {
	log.Fatal("elevation: the elevated core stub exists only on Windows")
}

func RunAttach([]string, func(Attached)) {
	log.Fatal("elevation: --attach exists only on Windows")
}
