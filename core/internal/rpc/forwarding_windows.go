// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"os"

	"FenOsaCore/internal/winipcfg"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing/common/control"
	"golang.org/x/sys/windows"
)

// watchForwarding warns about IPv4 forwarding on the adapter that the box sends through. Windows then ignores which
// interface a socket asks for, and the box's own traffic falls back into its Tun.
func watchForwarding(network adapter.NetworkManager) (stop func()) {
	changes, interfaces := network.NetworkMonitor(), network.InterfaceMonitor()
	if !network.AutoDetectInterface() || changes == nil || interfaces == nil {
		return nil
	}
	watch := startForwardingWatch(os.Stdout, func() string {
		if egress := interfaces.DefaultInterface(); egress != nil && forwards(egress.Index) {
			return egress.Name
		}
		return ""
	})
	anyChange := changes.RegisterCallback(watch.changed)
	otherEgress := interfaces.RegisterCallback(func(*control.Interface, int) { watch.changed() })
	return func() {
		changes.UnregisterCallback(anyChange)
		interfaces.UnregisterCallback(otherEgress)
		watch.stop()
	}
}

func forwards(index int) bool {
	luid, err := winipcfg.LUIDFromIndex(uint32(index))
	if err != nil {
		return false
	}
	settings, err := luid.IPInterface(windows.AF_INET)
	return err == nil && settings.ForwardingEnabled
}
