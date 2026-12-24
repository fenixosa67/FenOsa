// FenOsa · 2026-12-23 · GPL-3.0

package pfctl

import "errors"

// ErrIncomplete marks a run that never came to a result: it says nothing about the rules.
var ErrIncomplete = errors.New("did not finish")

// Reference is one counted "pf is on". macOS keeps pf enabled until the last one is released. The pid is that of the
// pfctl run that took it: the kernel hands out the same numbers again after "pfctl -d", so the number alone proves nothing.
type Reference struct {
	Token string
	PID   string
}

// Held is false for the zero value.
func (r Reference) Held() bool { return r.Token != "" }
