// FenOsa · 2026-12-23 · GPL-3.0

// Package process runs the user's extra core beside ours. That program is the user's own choice, so it never gets the
// rights that our core may have.
package process

import (
	"fmt"
	"os"
	"sync/atomic"
)

// label stands in front of everything about the extra core in the log.
const label = "Extra Core"

// Command says what to run.
type Command struct {
	Path  string
	Args  []string
	Quiet bool // keep the program's output out of the log
	// Scratch is a file or folder made for this run. It is deleted when the run is over, also one that never began.
	Scratch string
}

// Process is a running extra core.
type Process struct {
	child   child
	scratch string
	stopped atomic.Bool
}

// child is the part that depends on how the program was started.
type child interface {
	Wait() error
	Kill() error
}

// Start runs the program with the rights of the user who started FenOsa.
func Start(command Command) (*Process, error) {
	running, err := launch(command)
	if err != nil {
		discard(command.Scratch)
		return nil, err
	}
	p := &Process{child: running, scratch: command.Scratch}
	go p.watch(command.Path)
	return p, nil
}

func (p *Process) watch(path string) {
	fmt.Println(path, ":", "process started, waiting for it to end")
	_ = p.child.Wait()
	if !p.stopped.Load() {
		// The window looks for this line.
		fmt.Println("Extra process exited unexpectedly")
	}
	discard(p.scratch)
}

// Stop ends the program. It may be called more than once.
func (p *Process) Stop() {
	p.stopped.Store(true)
	_ = p.child.Kill()
	discard(p.scratch)
}

func discard(scratch string) {
	if scratch != "" {
		_ = os.RemoveAll(scratch)
	}
}
