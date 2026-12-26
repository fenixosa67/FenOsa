// FenOsa · 2026-12-25 · GPL-3.0

package mobile

import (
	"net"
	"strings"
	"testing"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing/common/control"
	"github.com/sagernet/sing/common/logger"
	N "github.com/sagernet/sing/common/network"
)

// shyPhone names its networks only after having been asked a few times.
type shyPhone struct {
	Platform
	refusals int
}

func (p *shyPhone) Interfaces() string {
	if p.refusals > 0 {
		p.refusals--
		return "[]"
	}
	return `[{"index":7,"mtu":1500,"name":"wlan0","addresses":["10.0.0.2/24"],"flags":65,"kind":"wifi"}]`
}

// The stack of the tunnel must not get hold of what is below, but has to be told that the server has answered.
func TestPlainConnection(t *testing.T) {
	inner, other := net.Pipe()
	defer other.Close()
	defer inner.Close()
	reporter := &answered{Conn: inner}
	conn := plainTracker{}.RoutedConnection(t.Context(), reporter, adapter.InboundContext{}, nil, nil)
	if _, found := N.CastWriter[*answered](conn); found {
		t.Error("can be written past")
	}
	if _, found := N.CastReader[*answered](conn); found {
		t.Error("can be read past")
	}
	if err := N.ReportConnHandshakeSuccess(conn, nil); err != nil || !reporter.heard {
		t.Error("does not hear of the answer", err)
	}
}

type answered struct {
	net.Conn
	heard bool
}

func (a *answered) HandshakeSuccess() error {
	a.heard = true
	return nil
}

func TestLogWithoutColors(t *testing.T) {
	e := NewEngine(nil)
	logWriter{e}.WriteMessage(log.LevelError, "\x1b[31mERROR\x1b[0m[0001] [\x1b[38;5;173m314\x1b[0m 10ms] connection closed")
	if line := e.lines[0]; !strings.HasSuffix(line, "error ERROR[0001] [314 10ms] connection closed") {
		t.Errorf("%q", line)
	}
}

type fakeNetworks struct {
	adapter.NetworkManager
	phone  *phone
	finder *control.DefaultInterfaceFinder
	known  []adapter.NetworkInterface
}

func (n *fakeNetworks) InterfaceFinder() control.InterfaceFinder { return n.finder }

func (n *fakeNetworks) UpdateInterfaces() error {
	found, err := n.phone.NetworkInterfaces()
	if err != nil {
		return err
	}
	n.known = found
	all := make([]control.Interface, 0, len(found))
	for _, item := range found {
		all = append(all, item.Interface)
	}
	n.finder.UpdateInterfaces(all)
	return nil
}

func TestNetworkIsFoundAfterRefusals(t *testing.T) {
	android := &shyPhone{}
	p := &phone{platform: android}
	networks := &fakeNetworks{phone: p, finder: control.NewDefaultInterfaceFinder()}
	_ = p.Initialize(networks)
	m := p.CreateDefaultInterfaceMonitor(logger.NOP()).(*monitor)

	android.refusals = 2
	m.changed(7)
	if current := m.DefaultInterface(); current == nil || current.Name != "wlan0" {
		t.Fatalf("after two refusals the network is %v", current)
	}

	// A phone that names nothing at all must not take away what is known.
	android.refusals = 100
	m.changed(7)
	if len(networks.known) != 1 || m.DefaultInterface() == nil {
		t.Fatalf("known: %v, current: %v", networks.known, m.DefaultInterface())
	}

	m.changed(-1)
	if m.DefaultInterface() != nil {
		t.Fatal("without a network there must be none")
	}
}
