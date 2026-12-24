// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"fmt"
	"strings"

	"FenOsaCore/internal/usertoken"
	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

// checkStub: any program of the user can run the task and give it an address. Only the installed core may, in the same
// session and under the same account.
func (h *heir) checkStub(core string) error {
	program, err := winproc.ResolvedImage(h.process)
	if err != nil {
		return fmt.Errorf("read the stub's executable: %w", err)
	}
	if !strings.EqualFold(program, winproc.ResolvedPath(core)) {
		return fmt.Errorf("the stub is %q, not the granted %q", program, core)
	}
	if err = sameSession(h.stub); err != nil {
		return err
	}
	return sameUser(h.process)
}

func sameSession(pid uint32) error {
	theirs, err := winproc.Session(pid)
	if err != nil {
		return fmt.Errorf("read the stub's session: %w", err)
	}
	ours, err := winproc.Session(windows.GetCurrentProcessId())
	if err != nil {
		return fmt.Errorf("read the session: %w", err)
	}
	if theirs != ours {
		return fmt.Errorf("the stub runs in session %d, not %d", theirs, ours)
	}
	return nil
}

func sameUser(process windows.Handle) error {
	theirs, err := usertoken.User(process)
	if err != nil {
		return fmt.Errorf("read the stub's user: %w", err)
	}
	ours, err := usertoken.User(windows.CurrentProcess())
	if err != nil {
		return fmt.Errorf("read the user: %w", err)
	}
	if !windows.EqualSid(theirs, ours) {
		return fmt.Errorf("the stub runs as %s, not %s", theirs, ours)
	}
	return nil
}

// checkWindow makes sure that the granted FenOsa started the stub. The handle it opens stays open until this process
// ends, so the pid cannot go to another process while we watch it.
func (h *heir) checkWindow(pid uint32, granted string) error {
	const access = windows.SYNCHRONIZE | windows.PROCESS_QUERY_LIMITED_INFORMATION
	window, err := windows.OpenProcess(access, false, pid)
	if err != nil {
		return fmt.Errorf("open FenOsa's process: %w", err)
	}
	program, err := winproc.ResolvedImage(window)
	if err != nil {
		return fmt.Errorf("read FenOsa's executable: %w", err)
	}
	if !strings.EqualFold(program, winproc.ResolvedPath(granted)) {
		return fmt.Errorf("the stub's parent is %q, not the granted %q", program, granted)
	}
	parent, err := winproc.Parent(h.stub)
	if err != nil {
		return err
	}
	if parent != pid {
		return fmt.Errorf("pid %d is not the stub's parent", pid)
	}
	return startedInOrder(window, h.process, pid)
}

// startedInOrder: Windows remembers the parent's pid even after the parent is gone. If that number belongs to another
// process by now, the "parent" is younger than its child.
func startedInOrder(parent, child windows.Handle, parentPID uint32) error {
	parentStart, err := winproc.StartTime(parent)
	if err != nil {
		return err
	}
	childStart, err := winproc.StartTime(child)
	if err != nil {
		return err
	}
	if parentStart > childStart {
		return fmt.Errorf("pid %d was reused after the stub started", parentPID)
	}
	return nil
}
