// FenOsa · 2026-12-23 · GPL-3.0

// Package proclist lists the programs that run now, for picking one in a routing rule.
package proclist

import "path/filepath"

// Entry is a running program. On Windows a service that lives inside svchost.exe has an entry of its own: Path is then
// the service's library, and Service its display name.
type Entry struct {
	PID     uint32
	Name    string
	Path    string
	Service string
}

func program(pid uint32, path string) Entry {
	return Entry{PID: pid, Name: filepath.Base(path), Path: path}
}
