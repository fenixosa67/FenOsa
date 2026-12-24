// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"errors"
	"fmt"

	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

// The sources are tried from the best to the last resort. The linked token is what the user would have without UAC.
// The next two serve a core that runs as SYSTEM and has no user of its own. The last one needs nothing from outside.
var sources = []struct {
	name string
	open func(own windows.Token) (windows.Token, error)
}{
	{"linked token", withoutElevation},
	{"session token", fromSession},
	{"shell token", fromShell},
	{"restricted self token", restricted},
}

// Unprivileged returns a token with the ordinary rights of the user and the name of the way that led to it. The token is
// zero when the core has no rights to drop.
func Unprivileged() (windows.Token, string, error) {
	own, err := Own(windows.TOKEN_QUERY | windows.TOKEN_DUPLICATE)
	if err != nil {
		return 0, "", fmt.Errorf("cannot open process token: %w", err)
	}
	defer own.Close()
	if !own.IsElevated() {
		return 0, "", nil
	}
	var failures []error
	for _, source := range sources {
		token, err := source.open(own)
		if err == nil {
			return token, source.name, nil
		}
		failures = append(failures, fmt.Errorf("%s: %w", source.name, err))
	}
	return 0, "", fmt.Errorf("cannot obtain an unprivileged user token: %w", errors.Join(failures...))
}

// withoutElevation duplicates the token, or the one UAC keeps beside it when the token itself is elevated.
func withoutElevation(token windows.Token) (windows.Token, error) {
	if !token.IsElevated() {
		return primary(token)
	}
	linked, err := token.GetLinkedToken()
	if err != nil {
		return 0, fmt.Errorf("elevated token has no linked token: %w", err)
	}
	defer linked.Close()
	if linked.IsElevated() {
		return 0, errors.New("linked token is still elevated")
	}
	return primary(linked)
}

// firstOf takes the first candidate whose user can be had without elevation, or every reason why none could.
func firstOf(kind string, ids []uint32, open func(id uint32) (windows.Token, error)) (windows.Token, error) {
	var failures []error
	for _, id := range ids {
		token, err := open(id)
		if err == nil {
			var ordinary windows.Token
			ordinary, err = withoutElevation(token)
			token.Close()
			if err == nil {
				return ordinary, nil
			}
		}
		failures = append(failures, fmt.Errorf("%s %d: %w", kind, id, err))
	}
	return 0, errors.Join(failures...)
}

// fromSession asks for the user who is logged on. Windows answers only a core that runs as SYSTEM.
func fromSession(windows.Token) (windows.Token, error) {
	ids := usableSessions()
	if len(ids) == 0 {
		return 0, errors.New("no active session")
	}
	return firstOf("session", ids, func(id uint32) (windows.Token, error) {
		var token windows.Token
		err := windows.WTSQueryUserToken(id, &token)
		return token, err
	})
}

// fromShell borrows the token of an explorer.exe. All of them are tried, because a second user may be logged on.
func fromShell(windows.Token) (windows.Token, error) {
	pids := orderShells(runningShells(), usableSessions())
	if len(pids) == 0 {
		return 0, errors.New("no explorer.exe in a usable session")
	}
	return firstOf("pid", pids, tokenOf)
}

// tokenOf first asks for the right that the documentation names. A hardened process grants only the limited one, which
// newer versions of Windows accept as well.
func tokenOf(pid uint32) (windows.Token, error) {
	var failures []error
	for _, access := range []uint32{windows.PROCESS_QUERY_INFORMATION, windows.PROCESS_QUERY_LIMITED_INFORMATION} {
		process, err := windows.OpenProcess(access, false, pid)
		if err == nil {
			var token windows.Token
			err = windows.OpenProcessToken(process, windows.TOKEN_DUPLICATE|windows.TOKEN_QUERY, &token)
			windows.CloseHandle(process)
			if err == nil {
				return token, nil
			}
		}
		failures = append(failures, err)
	}
	return 0, errors.Join(failures...)
}

func runningShells() []shell {
	processes, _ := winproc.Snapshot()
	var shells []shell
	for _, process := range processes {
		if isShell(process.Name) {
			session, err := winproc.Session(process.PID)
			shells = append(shells, shell{pid: process.PID, session: session, known: err == nil})
		}
	}
	return shells
}
