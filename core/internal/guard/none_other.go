// FenOsa · 2026-12-23 · GPL-3.0

//go:build !windows && !linux && !darwin

package guard

import "runtime"

func newWall() (wall, error) {
	return nil, fail(codeUnsupported, "the kill switch is not supported on %s", runtime.GOOS)
}
