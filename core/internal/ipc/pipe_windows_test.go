// FenOsa · 2026-12-23 · GPL-3.0

package ipc

import (
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/tailscale/go-winio"
)

func listen(t *testing.T) (string, net.Listener) {
	t.Helper()
	name := fmt.Sprintf(`\\.\pipe\fenosa-ipc-test-%d-%d`, os.Getpid(), time.Now().UnixNano())
	listener, err := winio.ListenPipe(name, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { listener.Close() })
	return name, listener
}

func TestConnectTalksToTheExpectedProcess(t *testing.T) {
	quiet(t)
	name, listener := listen(t)
	go func() {
		conn, err := listener.Accept()
		if err != nil {
			return
		}
		defer conn.Close()
		_, _ = io.CopyN(conn, conn, 5)
	}()
	conn, err := Connect(name, os.Getpid())
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	if err = conn.SetDeadline(time.Now().Add(5 * time.Second)); err != nil {
		t.Fatal(err)
	}
	if _, err = conn.Write([]byte("hello")); err != nil {
		t.Fatal(err)
	}
	answer := make([]byte, 5)
	if _, err = io.ReadFull(conn, answer); err != nil || string(answer) != "hello" {
		t.Errorf("got %q, %v", answer, err)
	}
	if conn.RemoteAddr().Network() != "pipe" || conn.LocalAddr().String() != "pipe" {
		t.Error("the ends have no names")
	}
}

func TestConnectRefusesAnotherServer(t *testing.T) {
	logged := quiet(t)
	name, listener := listen(t)
	go listener.Accept()
	_, err := Connect(name, os.Getpid()+1)
	want := fmt.Sprintf("ipc: pipe server pid %d does not match expected parent pid %d", os.Getpid(), os.Getpid()+1)
	if err == nil || err.Error() != want {
		t.Errorf("got %v, want %s", err, want)
	}
	if logged.Len() != 0 {
		t.Errorf("it was tried again: %s", logged)
	}
}

func TestReadDeadline(t *testing.T) {
	quiet(t)
	name, listener := listen(t)
	go listener.Accept()
	conn, err := Connect(name, os.Getpid())
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	if err = conn.SetReadDeadline(time.Now().Add(50 * time.Millisecond)); err != nil {
		t.Fatal(err)
	}
	if _, err = conn.Read(make([]byte, 1)); !errors.Is(err, os.ErrDeadlineExceeded) && !isTimeout(err) {
		t.Errorf("got %v, want a time-out", err)
	}
}

func isTimeout(err error) bool {
	timeout, ok := err.(interface{ Timeout() bool })
	return ok && timeout.Timeout()
}

func TestMissingPipe(t *testing.T) {
	_, err := openPipe(`\\.\pipe\fenosa-ipc-test-missing`)
	if !errors.Is(err, os.ErrNotExist) || !strings.HasPrefix(err.Error(), `open \\.\pipe\fenosa-ipc-test-missing: `) {
		t.Errorf("got %v", err)
	}
}
