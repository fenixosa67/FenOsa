// FenOsa · 2026-12-23 · GPL-3.0

// Package winproc answers questions about other Windows processes: which there are, who started them and where their
// programs lie.
package winproc

import (
	"errors"
	"fmt"
	"unsafe"

	"golang.org/x/sys/windows"
)

// Process is one line of the system's process snapshot.
type Process struct {
	PID    uint32
	Parent uint32 // kept by Windows after the parent is gone, so the number may belong to a stranger by now
	Name   string
}

// Snapshot lists the processes that run now. An error in the middle comes together with what was read before it.
func Snapshot() ([]Process, error) {
	handle, err := windows.CreateToolhelp32Snapshot(windows.TH32CS_SNAPPROCESS, 0)
	if err != nil {
		return nil, err
	}
	defer windows.CloseHandle(handle)

	var found []Process
	entry := windows.ProcessEntry32{Size: uint32(unsafe.Sizeof(windows.ProcessEntry32{}))}
	for err = windows.Process32First(handle, &entry); err == nil; err = windows.Process32Next(handle, &entry) {
		found = append(found, Process{
			PID:    entry.ProcessID,
			Parent: entry.ParentProcessID,
			Name:   windows.UTF16ToString(entry.ExeFile[:]),
		})
	}
	if errors.Is(err, windows.ERROR_NO_MORE_FILES) {
		err = nil
	}
	return found, err
}

// Session is the logon session a process runs in.
func Session(pid uint32) (uint32, error) {
	var id uint32
	err := windows.ProcessIdToSessionId(pid, &id)
	return id, err
}

// ImageName is the program of an opened process, as Windows spells it.
func ImageName(process windows.Handle) (string, error) {
	var err error
	// Nearly every path fits the first size.
	for _, length := range []uint32{1024, windows.MAX_LONG_PATH} {
		buffer, size := make([]uint16, length), length
		err = windows.QueryFullProcessImageName(process, 0, &buffer[0], &size)
		if err == nil {
			return windows.UTF16ToString(buffer[:size]), nil
		}
		if !errors.Is(err, windows.ERROR_INSUFFICIENT_BUFFER) {
			break
		}
	}
	return "", fmt.Errorf("QueryFullProcessImageName: %w", err)
}

// ImageNameOf opens the process for the question.
func ImageNameOf(pid uint32) (string, error) {
	process, err := windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION, false, pid)
	if err != nil {
		return "", fmt.Errorf("OpenProcess: %w", err)
	}
	defer windows.CloseHandle(process)
	return ImageName(process)
}

// Parent is the pid of the process that started pid. That process may be gone and its number in use again; compare the
// start times to be sure.
func Parent(pid uint32) (uint32, error) {
	processes, err := Snapshot()
	for _, process := range processes {
		if process.PID == pid {
			return process.Parent, nil
		}
	}
	if err != nil {
		return 0, fmt.Errorf("process snapshot: %w", err)
	}
	return 0, fmt.Errorf("process %d is not in the process snapshot", pid)
}

// StartTime is good for comparing two processes.
func StartTime(process windows.Handle) (int64, error) {
	var start, end, kernel, user windows.Filetime
	if err := windows.GetProcessTimes(process, &start, &end, &kernel, &user); err != nil {
		return 0, fmt.Errorf("GetProcessTimes: %w", err)
	}
	return start.Nanoseconds(), nil
}
