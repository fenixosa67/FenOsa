// FenOsa · 2026-12-25 · GPL-3.0

package mobile

import (
	"testing"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing/common/control"
	"github.com/sagernet/sing/common/logger"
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
