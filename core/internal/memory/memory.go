// FenOsa · 2026-12-26 · GPL-3.0

// Package memory holds how much memory the user lets the core have.
package memory

import (
	"math"
	"runtime/debug"
	"sync/atomic"
)

// DefaultLimitMiB is for a core that nobody has told anything else.
const DefaultLimitMiB = 2048

var unlimited atomic.Bool

// SetLimit is a soft limit: close to it the garbage collector runs more often, and what is really in use stays. Without a limit (0) it
// takes its time, and nothing ends the core however much it keeps.
func SetLimit(mib int) {
	unlimited.Store(mib <= 0)
	if mib <= 0 {
		debug.SetMemoryLimit(math.MaxInt64)
		return
	}
	debug.SetMemoryLimit(int64(mib) << 20)
}

func Unlimited() bool { return unlimited.Load() }
