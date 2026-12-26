// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"net"
	"testing"
	"testing/synctest"
	"time"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	M "github.com/sagernet/sing/common/metadata"
)

func TestChainVisitsEachOnce(t *testing.T) {
	box := newTestBox(
		&outbound{tag: "a", through: []string{"b", "c", "missing"}},
		&outbound{tag: "b", through: []string{"d"}},
		&outbound{tag: "c", through: []string{"d", "a"}},
		&outbound{tag: "d"},
	)
	var visited string
	for tag := range chain(box, "a") {
		visited += tag
	}
	if visited != "acdb" {
		t.Error(visited)
	}
}

func TestTimeouts(t *testing.T) {
	box := newTestBox(
		&outbound{tag: "plain"},
		&tunnel{outbound{tag: "wireguard"}},
		&outbound{tag: "through wireguard", through: []string{"wireguard"}},
		newVPN("vpn", adapter.IKEv2StateConnected),
		&outbound{tag: "dnstt", kind: C.TypeDNSTT, through: []string{"masterdns"}},
		&outbound{tag: "masterdns", kind: C.TypeMasterDNS},
		&outbound{tag: "bridge"},
	)
	XrayProbeRoutes{"bridge": {need: need{10 * time.Second, 30 * time.Second}}}.Register(box.ctx)
	tests := []struct {
		tag          string
		cold         bool
		first, later time.Duration
	}{
		{"plain", true, 5 * time.Second, 5 * time.Second},
		{"wireguard", true, 10 * time.Second, 5 * time.Second},
		{"wireguard", false, 5 * time.Second, 5 * time.Second},
		{"through wireguard", true, 10 * time.Second, 5 * time.Second},
		{"vpn", true, 5 * time.Second, 5 * time.Second},
		{"dnstt", false, 125 * time.Second, 5 * time.Second},
		{"bridge", false, 40 * time.Second, 10 * time.Second},
	}
	for _, test := range tests {
		exit, err := newExit(box, test.tag)
		if err != nil {
			t.Fatal(err)
		}
		if first, later := exit.timeouts(test.cold, 5*time.Second); first != test.first || later != test.later {
			t.Errorf("%s: %v %v", test.tag, first, later)
		}
	}
}

func TestAwaitTunnels(t *testing.T) {
	status := func(state, failure, last string) adapter.IKEv2Status {
		return adapter.IKEv2Status{State: state, Error: failure, LastError: last}
	}
	tests := []struct {
		name  string
		after adapter.IKEv2Status
		want  string
		takes time.Duration
	}{
		{"up", status(adapter.IKEv2StateConnected, "", ""), "", time.Second},
		{"refused", status(adapter.IKEv2StateError, "bad password", ""), "ikev2-client: bad password", time.Second},
		{"question", status("auth-pending", "", ""), "ikev2-client: waiting for authentication", time.Second},
		{"slow", status(adapter.IKEv2StateConnecting, "", ""), "ikev2-client: handshake: context deadline exceeded", handshakeTimeout},
		{"no server", status(adapter.IKEv2StateConnecting, "", "no reply"), "ikev2-client: handshake: context deadline exceeded: no reply", handshakeTimeout},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			synctest.Test(t, func(t *testing.T) {
				vpn := newVPN("vpn", adapter.IKEv2StateConnecting)
				exit, err := newExit(newTestBox(&outbound{tag: "exit", through: []string{"vpn"}}, vpn), "exit")
				if err != nil {
					t.Fatal(err)
				}
				begin := time.Now()
				time.AfterFunc(time.Second, func() { vpn.become(test.after) })
				if text := errorText(exit.awaitTunnels(t.Context())); text != test.want {
					t.Error(text)
				}
				if took := time.Since(begin); took != test.takes {
					t.Errorf("took %v", took)
				}
			})
		})
	}
}

type countedConn struct {
	net.Conn
	closed chan struct{}
}

func (c countedConn) Close() error {
	c.closed <- struct{}{}
	return nil
}

func TestConnectionsEndWithTheTest(t *testing.T) {
	closed := make(chan struct{}, 3)
	late := make(chan struct{})
	var dialed context.Context
	exit, err := newExit(newTestBox(&outbound{tag: "exit", dial: func(ctx context.Context, network string, to M.Socksaddr) (net.Conn, error) {
		if to.Port == 2 {
			<-late
		} else {
			dialed = ctx
		}
		return countedConn{closed: closed}, nil
	}}), "exit")
	if err != nil {
		t.Fatal(err)
	}
	dialer, disconnect := exit.connect(t.Context())
	request, cancel := context.WithCancel(t.Context())
	if _, err := dialer.DialContext(request, "tcp", "192.0.2.1:1"); err != nil {
		t.Fatal(err)
	}
	cancel()
	if dialed.Err() != nil {
		t.Error("the connection depends on the request")
	}
	result := make(chan error)
	go func() {
		_, err := dialer.DialContext(t.Context(), "tcp", "192.0.2.1:2")
		result <- err
	}()
	time.Sleep(20 * time.Millisecond)
	disconnect()
	<-closed
	if dialed.Err() == nil {
		t.Error("the test's context goes on")
	}
	close(late)
	if err := <-result; !errors.Is(err, net.ErrClosed) {
		t.Error(err)
	}
	<-closed
	if _, err := dialer.DialContext(t.Context(), "tcp", "192.0.2.1:1"); !errors.Is(err, net.ErrClosed) {
		t.Error(err)
	}
}
