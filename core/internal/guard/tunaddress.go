// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"net"
	"net/netip"
	"slices"
)

// hasAddressOf wants the very address of the Tun. An address from the same range is not enough, since the local network
// may use that range too.
func hasAddressOf(addresses []net.Addr, tun []netip.Prefix) bool {
	return slices.ContainsFunc(addresses, func(address net.Addr) bool {
		network, ok := address.(*net.IPNet)
		if !ok {
			return false
		}
		ip, ok := netip.AddrFromSlice(network.IP)
		return ok && slices.ContainsFunc(tun, func(prefix netip.Prefix) bool {
			return prefix.Addr().Unmap() == ip.Unmap()
		})
	})
}
