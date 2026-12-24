// FenOsa · 2026-12-23 · GPL-3.0

package ipc

import (
	"fmt"
	"io"
	"net"
	"time"

	"github.com/tailscale/go-winio"
	"golang.org/x/sys/windows"
)

// pipeFile is what winio makes of an overlapped handle. It can already do everything but name its ends.
type pipeFile interface {
	io.ReadWriteCloser
	SetReadDeadline(time.Time) error
	SetWriteDeadline(time.Time) error
}

type pipeConn struct{ pipeFile }

// Adopt turns an overlapped pipe handle into a connection, which owns the handle from then on. After an error the
// handle still belongs to the caller.
func Adopt(pipe windows.Handle) (net.Conn, error) {
	file, err := winio.NewOpenFile(pipe)
	if err != nil {
		return nil, err
	}
	full, ok := file.(pipeFile)
	if !ok {
		return nil, fmt.Errorf("a pipe opened as %T has no deadlines", file)
	}
	return pipeConn{full}, nil
}

func (c pipeConn) SetDeadline(t time.Time) error {
	if err := c.SetReadDeadline(t); err != nil {
		return err
	}
	return c.SetWriteDeadline(t)
}

func (pipeConn) LocalAddr() net.Addr  { return pipeAddr{} }
func (pipeConn) RemoteAddr() net.Addr { return pipeAddr{} }

type pipeAddr struct{}

func (pipeAddr) Network() string { return "pipe" }
func (pipeAddr) String() string  { return "pipe" }
