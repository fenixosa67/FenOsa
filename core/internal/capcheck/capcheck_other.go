// FenOsa · 2026-12-23 · GPL-3.0

//go:build !linux && !darwin

package capcheck

// Current knows nothing here: on Windows the caller asks for the elevated token instead.
func Current() Rights { return Rights{} }

func nftablesUsable() (*bool, string) { return nil, "" }

func kernelRelease() string { return "" }
