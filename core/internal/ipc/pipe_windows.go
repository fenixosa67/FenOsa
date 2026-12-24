// FenOsa · 2026-12-23 · GPL-3.0

package ipc

import (
	"errors"
	"net"
	"os"
	"time"

	"golang.org/x/sys/windows"
)

// How long a pipe whose instances are all taken is asked again within one attempt.
const (
	busyLimit = 5 * time.Second
	busyPause = 10 * time.Millisecond
)

func dial(name string, server int) (net.Conn, error) {
	pipe, err := dialHandle(name, server)
	if err != nil {
		return nil, err
	}
	conn, err := Adopt(pipe)
	if err != nil {
		windows.CloseHandle(pipe)
		return nil, err
	}
	return conn, nil
}

// ConnectHandle is Connect for a pipe that another process will use. The handle stays off this process's completion
// port, because a file can be bound to one port only.
func ConnectHandle(name string, server int) (windows.Handle, error) {
	return persist(pause, func() (windows.Handle, error) { return dialHandle(name, server) })
}

func dialHandle(name string, server int) (windows.Handle, error) {
	pipe, err := openPipe(name)
	if err != nil {
		return 0, err
	}
	if err = CheckServer(pipe, server); err != nil {
		windows.CloseHandle(pipe)
		return 0, err
	}
	return pipe, nil
}

// openPipe shows the server nothing about us: SECURITY_ANONYMOUS keeps it from acting under the core's identity.
func openPipe(name string) (windows.Handle, error) {
	path, err := windows.UTF16PtrFromString(name)
	if err != nil {
		return 0, err
	}
	const access = windows.GENERIC_READ | windows.GENERIC_WRITE
	const flags = windows.FILE_FLAG_OVERLAPPED | windows.SECURITY_SQOS_PRESENT | windows.SECURITY_ANONYMOUS
	for deadline := time.Now().Add(busyLimit); ; time.Sleep(busyPause) {
		pipe, err := windows.CreateFile(path, access, 0, nil, windows.OPEN_EXISTING, flags, 0)
		if err == nil {
			return pipe, nil
		}
		if !errors.Is(err, windows.ERROR_PIPE_BUSY) || time.Now().After(deadline) {
			return 0, &os.PathError{Op: "open", Path: name, Err: err}
		}
	}
}

// CheckServer makes sure that the process server created the pipe.
func CheckServer(pipe windows.Handle, server int) error {
	var pid uint32
	if err := windows.GetNamedPipeServerProcessId(pipe, &pid); err != nil {
		return stranger("GetNamedPipeServerProcessId: %v", err)
	}
	if int(pid) != server {
		return stranger("pipe server pid %d does not match expected parent pid %d", pid, server)
	}
	return nil
}
