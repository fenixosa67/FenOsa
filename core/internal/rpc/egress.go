// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"FenOsaCore/internal/netmon"

	"github.com/sagernet/sing/common/control"
)

// egress is how traffic has to leave the computer without going through our own Tun.
func (c *core) egress() (interfaceName string, mark uint32) {
	return nameOf(netmon.DefaultInterface()), c.redirectMark.Load()
}

func nameOf(network *control.Interface) string {
	if network == nil {
		return ""
	}
	return network.Name
}

// followNetwork moves the running Xray instances to the new interface when the network changes. It has to come before
// the first question, because the answers read the monitor.
func (c *core) followNetwork() {
	netmon.Start()
	monitor := netmon.Monitor()
	if monitor == nil {
		return
	}
	monitor.RegisterCallback(func(network *control.Interface, _ int) {
		// The interface comes from the call: the monitor itself may still name the one before.
		for _, instance := range c.xray.Load().Instances() {
			instance.SetEgress(nameOf(network), c.redirectMark.Load())
		}
	})
}
