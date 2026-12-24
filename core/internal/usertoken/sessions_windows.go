// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"unsafe"

	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

// usableSessions: our own first, then the one at the screen, then every other one that is active.
func usableSessions() []uint32 {
	own, err := winproc.Session(windows.GetCurrentProcessId())
	if err != nil {
		own = noSession
	}
	return orderSessions(append([]uint32{own, windows.WTSGetActiveConsoleSessionId()}, activeSessions()...)...)
}

func activeSessions() []uint32 {
	var list *windows.WTS_SESSION_INFO
	var count uint32
	if err := windows.WTSEnumerateSessions(0, 0, 1, &list, &count); err != nil {
		return nil
	}
	defer windows.WTSFreeMemory(uintptr(unsafe.Pointer(list)))
	var ids []uint32
	for _, session := range unsafe.Slice(list, count) {
		if session.State == windows.WTSActive {
			ids = append(ids, session.SessionID)
		}
	}
	return ids
}
