// FenOsa · 2026-12-23 · GPL-3.0

package proclist

import (
	"path/filepath"
	"unsafe"

	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

// The idle process and the kernel have no program.
const (
	idlePID   = 0
	systemPID = 4
)

// List shows a process whose program is hidden from this user under its bare name. The services follow the processes.
func List() ([]Entry, error) {
	processes, err := winproc.Snapshot()
	if err != nil && len(processes) == 0 {
		return nil, err
	}
	volumes := winproc.ReadVolumes()
	var entries []Entry
	for _, process := range processes {
		if process.PID == idlePID || process.PID == systemPID {
			continue
		}
		if entry := describe(process, volumes); entry.Name != "" {
			entries = append(entries, entry)
		}
	}
	return append(entries, hostedServices()...), err
}

func describe(process winproc.Process, volumes winproc.Volumes) Entry {
	path, err := winproc.ImageNameOf(process.PID)
	if err != nil {
		path = volumes.DrivePath(kernelImageName(process.PID))
	}
	name := process.Name
	if path != "" {
		name = filepath.Base(path)
	}
	return Entry{PID: process.PID, Name: name, Path: path}
}

// kernelImageName asks the kernel by number. It needs no handle, so it also names what an unelevated core may not open.
func kernelImageName(pid uint32) string {
	buffer := make([]uint16, windows.MAX_LONG_PATH-1)
	query := struct {
		pid  uintptr
		name windows.NTUnicodeString
	}{
		pid:  uintptr(pid),
		name: windows.NTUnicodeString{MaximumLength: uint16(len(buffer) * 2), Buffer: &buffer[0]},
	}
	err := windows.NtQuerySystemInformation(windows.SystemProcessIdInformation,
		unsafe.Pointer(&query), uint32(unsafe.Sizeof(query)), nil)
	if err != nil {
		return ""
	}
	return windows.UTF16ToString(buffer[:query.name.Length/2])
}
