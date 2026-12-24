// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"slices"
	"strings"
)

// Session 0 belongs to the services, and the highest number means that nobody sits at the computer.
const (
	servicesSession = 0
	noSession       = 0xFFFFFFFF
)

// orderSessions puts the sessions with a user in the order in which their user is wanted, each once.
func orderSessions(candidates ...uint32) []uint32 {
	var ordered []uint32
	for _, id := range candidates {
		if id != servicesSession && id != noSession && !slices.Contains(ordered, id) {
			ordered = append(ordered, id)
		}
	}
	return ordered
}

// shell is a running explorer.exe. The session is not known when the process ended in the meantime.
type shell struct {
	pid     uint32
	session uint32
	known   bool
}

func isShell(name string) bool { return strings.EqualFold(name, "explorer.exe") }

// orderShells keeps the shells of the given sessions, the nearest session first: a child that runs as another user
// could not read the files we leave for it. Without any session every shell is worth a try.
func orderShells(shells []shell, sessions []uint32) []uint32 {
	var pids []uint32
	if len(sessions) == 0 {
		for _, shell := range shells {
			pids = append(pids, shell.pid)
		}
		return pids
	}
	for _, session := range sessions {
		for _, shell := range shells {
			if shell.known && shell.session == session {
				pids = append(pids, shell.pid)
			}
		}
	}
	return pids
}
