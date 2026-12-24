// FenOsa · 2026-12-23 · GPL-3.0

package proclist

import (
	"syscall"
	"unsafe"

	"golang.org/x/sys/unix"
)

// The numbers of proc_pidpath's system call, from xnu's bsd/sys/proc_info.h. Calling it directly needs no cgo.
const (
	procInfoCallPIDInfo = 0x2
	procPIDPathInfo     = 0xb
	procPIDPathInfoSize = 1024
)

// List leaves out the kernel and the processes whose program cannot be read.
func List() ([]Entry, error) {
	processes, err := unix.SysctlKinfoProcSlice("kern.proc.all")
	if err != nil {
		return nil, err
	}
	entries := make([]Entry, 0, len(processes))
	for _, process := range processes {
		pid := uint32(process.Proc.P_pid)
		if pid == 0 {
			continue
		}
		if path := ProgramPath(pid); path != "" {
			entries = append(entries, program(pid, path))
		}
	}
	return entries, nil
}

// ProgramPath is empty for a process that has ended or whose program may not be read.
func ProgramPath(pid uint32) string {
	path := make([]byte, procPIDPathInfoSize)
	_, _, errno := syscall.Syscall6(syscall.SYS_PROC_INFO, procInfoCallPIDInfo, uintptr(pid), procPIDPathInfo, 0,
		uintptr(unsafe.Pointer(&path[0])), procPIDPathInfoSize)
	if errno != 0 {
		return ""
	}
	return unix.ByteSliceToString(path)
}
