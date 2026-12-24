// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"unsafe"

	"golang.org/x/sys/unix"
)

// tunnelName asks the system for the name of the tunnel behind a file.
func tunnelName(file int) (string, error) {
	var request [unix.IFNAMSIZ + 64]byte
	_, _, errno := unix.Syscall(unix.SYS_IOCTL, uintptr(file), uintptr(unix.TUNGETIFF), uintptr(unsafe.Pointer(&request[0])))
	if errno != 0 {
		return "", errno
	}
	return unix.ByteSliceToString(request[:]), nil
}

func closeFile(file int) { _ = unix.Close(file) }
