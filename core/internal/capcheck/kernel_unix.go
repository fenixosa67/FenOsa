// FenOsa · 2026-12-23 · GPL-3.0

//go:build linux || darwin

package capcheck

import "golang.org/x/sys/unix"

func kernelRelease() string {
	var system unix.Utsname
	if err := unix.Uname(&system); err != nil {
		return ""
	}
	return unix.ByteSliceToString(system.Release[:])
}
