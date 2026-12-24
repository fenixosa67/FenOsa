// FenOsa · 2026-12-23 · GPL-3.0

//go:build linux || darwin

package xray

import (
	"net"
	"syscall"

	"golang.org/x/sys/unix"
)

// Xray opens its listeners with SO_REUSEPORT here. Two instances can hold the same port for a while, and a reserved port
// can stay reserved until the instance has it. The second matters: another Xray that took the port in between would
// share it without an error.
const listenersSharePorts = true

var reservation = net.ListenConfig{
	Control: func(_, _ string, socket syscall.RawConn) error {
		var failure error
		err := socket.Control(func(fd uintptr) {
			failure = unix.SetsockoptInt(int(fd), unix.SOL_SOCKET, unix.SO_REUSEPORT, 1)
		})
		if err != nil {
			return err
		}
		return failure
	},
}
