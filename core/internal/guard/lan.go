// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"net/netip"
	"slices"
	"strings"
)

// What counts as the local network: private and link-local addresses, multicast and broadcast.
var (
	lan4 = prefixes("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16", "224.0.0.0/4", "255.255.255.255/32")
	lan6 = prefixes("fe80::/10", "fc00::/7", "ff00::/8")
)

// lanDNSPorts stay closed towards the local network even when that is allowed. A router asked for a name passes the
// question on to the provider, outside of the tunnel.
var lanDNSPorts = []uint16{53, 853}

func prefixes(texts ...string) []netip.Prefix {
	parsed := make([]netip.Prefix, len(texts))
	for i, text := range texts {
		parsed[i] = netip.MustParsePrefix(text)
	}
	return parsed
}

func inLAN(address netip.Addr) bool {
	return slices.ContainsFunc(slices.Concat(lan4, lan6), func(prefix netip.Prefix) bool { return prefix.Contains(address) })
}

// lanResolvers finds the name servers of a resolv.conf that the closed ports cut off.
func lanResolvers(resolvConf string) []netip.Addr {
	var found []netip.Addr
	for line := range strings.Lines(resolvConf) {
		words := strings.Fields(line)
		if len(words) < 2 || words[0] != "nameserver" {
			continue
		}
		address, err := netip.ParseAddr(words[1])
		if err != nil {
			continue
		}
		if address = address.Unmap().WithZone(""); inLAN(address) {
			found = append(found, address)
		}
	}
	return found
}
