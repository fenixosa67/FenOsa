// FenOsa · 2026-12-23 · GPL-3.0

//go:build unix

package parentcheck

import "path/filepath"

const windowProgram = "FenOsa"

func samePath(a, b string) bool { return a == b }

func resolved(path string) string {
	if real, err := filepath.EvalSymlinks(path); err == nil {
		return real
	}
	return path
}
