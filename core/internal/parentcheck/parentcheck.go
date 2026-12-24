// FenOsa · 2026-12-23 · GPL-3.0

// Package parentcheck makes sure that the core serves only the FenOsa it was installed with. The core may have rights
// that the user's other programs lack, so none of them may start it and give it orders.
package parentcheck

import (
	"fmt"
	"log"
	"os"
	"path/filepath"
)

// The parent is asked for once, at the start: after its death the system would name another process.
var fenosa = os.Getppid()

// PID is FenOsa's process.
func PID() int { return fenosa }

// Adopt names FenOsa in the elevated copy of the core, whose own parent is the task scheduler. The caller has checked
// that process itself.
func Adopt(pid int) { fenosa = pid }

// Require ends the core unless FenOsa from the core's own folder started it.
func Require() {
	if !enforced {
		return
	}
	if err := check(fenosa); err != nil {
		log.Fatal(err)
	}
}

func check(pid int) error {
	parent, err := programOf(pid)
	if err != nil {
		return fmt.Errorf("parent check: cannot read parent executable: %v", err)
	}
	self, err := os.Executable()
	if err != nil {
		return fmt.Errorf("parent check: cannot read own executable: %v", err)
	}
	self = resolved(self)
	if !samePath(parent, filepath.Join(filepath.Dir(self), windowProgram)) {
		return fmt.Errorf("parent check failed: unexpected parent %q, selfPath is %q", parent, self)
	}
	return nil
}
