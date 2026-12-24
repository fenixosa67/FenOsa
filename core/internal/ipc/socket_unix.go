// FenOsa · 2026-12-23 · GPL-3.0

//go:build linux || darwin

package ipc

import (
	"net"
	"syscall"
)

func dial(path string, server int) (net.Conn, error) {
	conn, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: path, Net: "unix"})
	if err != nil {
		return nil, err
	}
	if err = checkPeer(conn, server); err != nil {
		conn.Close()
		return nil, err
	}
	return conn, nil
}

func checkPeer(conn syscall.Conn, server int) error {
	raw, err := conn.SyscallConn()
	if err != nil {
		return stranger("SyscallConn: %v", err)
	}
	var pid int
	var peerErr error
	if err = raw.Control(func(fd uintptr) { pid, peerErr = peerPID(int(fd)) }); err != nil {
		return stranger("Control: %v", err)
	}
	if peerErr != nil {
		return stranger("get peer pid: %v", peerErr)
	}
	if pid != server {
		return stranger("socket peer pid %d does not match expected parent pid %d", pid, server)
	}
	return nil
}
