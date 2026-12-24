// FenOsa · 2026-12-23 · GPL-3.0

//go:build !darwin

package guard

// CleanupStale has nothing to do here: Windows and Linux take the rules of a dead guard away themselves.
func CleanupStale() {}
