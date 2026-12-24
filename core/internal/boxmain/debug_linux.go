// FenOsa · 2026-12-23 · GPL-3.0

//go:build debug

package boxmain

import "syscall"

// peakMegabytes is the most memory the process ever had; Linux counts it in kilobytes.
func peakMegabytes() float64 {
	var use syscall.Rusage
	if err := syscall.Getrusage(syscall.RUSAGE_SELF, &use); err != nil {
		return 0
	}
	return float64(use.Maxrss) / 1024
}
