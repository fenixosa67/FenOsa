// FenOsa · 2026-12-23 · GPL-3.0

// Package elevation gives the Windows core administrator rights without asking the user each time. FenOsa has registered
// a scheduled task once, with one consent. The core that FenOsa starts has no special rights; it becomes a stub, runs
// the task, and the task starts a second copy of the core with full rights. The stub hands that copy its standard
// handles, a job object and the channel to FenOsa, and in the end repeats its exit code.
//
// The elevated copy trusts only what the task's own arguments say, since writing those took the user's consent.
// Everything from the stub is checked against them.
package elevation

import "net"

// TaskVariable holds the path of the task. FenOsa sets it when the core shall be elevated.
const TaskVariable = "FENOSA_ELEVATION_TASK"

// Mode is what the elevated copy is started for.
type Mode string

const (
	ModeCore  Mode = "core"
	ModeGuard Mode = "guard"
	ModeRenew Mode = "renew" // replaces the elevated copy itself after an update
)

// Attached is what the elevated copy got from its stub.
type Attached struct {
	Mode    Mode
	Window  int      // FenOsa's pid
	Stub    int      // the stub's pid
	Core    string   // the installed core that the consent was given for, and that the stub runs from
	Channel net.Conn // to FenOsa; only for ModeCore
}
