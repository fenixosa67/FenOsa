// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"net/netip"
	"slices"

	"golang.org/x/sys/windows"
)

// Of all rules that fit a packet the one with the highest weight decides.
const (
	weightEverything = 0
	weightAPI        = 9
	weightLink       = 10
	weightLAN        = 11
	weightLANDNS     = 12
	weightLoopback   = 13
	weightTun        = 14
	weightPrograms   = 15
)

const (
	protoIGMP   uint8 = 2
	protoTCP    uint8 = 6
	protoUDP    uint8 = 17
	protoICMPv6 uint8 = 58
)

// The places where Windows asks its filters. A connection is judged as a whole when it is opened or accepted, so the
// answers on an accepted connection need no rule of their own.
var (
	connect4  = []windows.GUID{layerALEAuthConnectV4}
	accept4   = []windows.GUID{layerALEAuthRecvAcceptV4}
	connect6  = []windows.GUID{layerALEAuthConnectV6}
	accept6   = []windows.GUID{layerALEAuthRecvAcceptV6}
	accept    = slices.Concat(accept4, accept6)
	any6      = slices.Concat(connect6, accept6)
	anyOwn    = slices.Concat(connect4, accept4, connect6, accept6)
	forwarded = []windows.GUID{layerIPForwardV4, layerIPForwardV6}
)

type rule struct {
	name   string
	layers []windows.GUID
	weight uint8
	block  bool
	when   []condition
}

// condition compares one field. Several conditions on the same field are alternatives, those on different fields must
// all be true.
type condition struct {
	field windows.GUID
	// value is a number of the field's own size, an address, a prefix, a program or loopback.
	value any
}

type loopback struct{}

type tunAdapter struct {
	luid  uint64
	index uint32
}

func oneOf[T any](field windows.GUID, values ...T) []condition {
	conditions := make([]condition, len(values))
	for i, value := range values {
		conditions[i] = condition{field, value}
	}
	return conditions
}

// udp is what DHCP rules have in common.
func udp(localPort, remotePort uint16, more ...[]condition) []condition {
	return slices.Concat(oneOf(conditionIPProtocol, protoUDP), oneOf(conditionIPLocalPort, localPort),
		oneOf(conditionIPRemotePort, remotePort), slices.Concat(more...))
}

func icmp6(kinds ...uint16) []condition {
	return slices.Concat(oneOf(conditionIPProtocol, protoICMPv6), oneOf(conditionICMPType, kinds...))
}

// neighbour is a message of the neighbour discovery. All of those have code 0.
func neighbour(kind uint16, more ...condition) []condition {
	return slices.Concat(icmp6(kind), oneOf(conditionICMPCode, uint16(0)), more)
}

// blockRules hold back whatever no other rule lets through.
func blockRules() []rule {
	return []rule{{"block everything else", slices.Concat(anyOwn, forwarded), weightEverything, true, nil}}
}

// lastingRules are those that do not depend on the Tun.
func lastingRules(settings *settings, programs []*fwpByteBlob) []rule {
	rules := []rule{
		{"permit FenOsa", anyOwn, weightPrograms, false, oneOf(conditionALEAppID, programs...)},
		{"permit loopback", anyOwn, weightLoopback, false, oneOf(conditionFlags, loopback{})},
	}
	if settings.apiPort != 0 {
		rules = append(rules, rule{"permit the FenOsa API", accept, weightAPI, false, slices.Concat(
			oneOf(conditionIPProtocol, protoTCP), oneOf(conditionIPLocalPort, settings.apiPort))})
	}
	if settings.allowLAN {
		rules = append(rules, lanRules(lan4, connect4, accept4, layerIPForwardV4)...)
		rules = append(rules, lanRules(lan6, connect6, accept6, layerIPForwardV6)...)
	}
	return append(rules, linkRules()...)
}

func lanRules(lan []netip.Prefix, connect, accept []windows.GUID, forward windows.GUID) []rule {
	remote := oneOf(conditionIPRemoteAddress, lan...)
	dns := slices.Concat(oneOf(conditionIPProtocol, protoTCP, protoUDP), oneOf(conditionIPRemotePort, lanDNSPorts...))
	inside := slices.Concat(oneOf(conditionIPSourceAddress, lan...), oneOf(conditionIPDestinationAddress, lan...))
	return []rule{
		{"block DNS to the LAN", connect, weightLANDNS, true, slices.Concat(remote, dns)},
		{"permit LAN", slices.Concat(connect, accept), weightLAN, false, remote},
		{"permit forwarding within the LAN", []windows.GUID{forward}, weightLAN, false, inside},
	}
}

// linkRules keep the computer itself on the network: addresses, neighbours and multicast groups.
func linkRules() []rule {
	linkLocal := netip.MustParsePrefix("fe80::/10")
	localLink := oneOf(conditionIPLocalAddress, linkLocal)
	remoteLink := oneOf(conditionIPRemoteAddress, linkLocal)
	dhcpServers6 := oneOf(conditionIPRemoteAddress, netip.MustParseAddr("ff02::1:2"), netip.MustParseAddr("ff05::1:3"))
	allRouters := oneOf(conditionIPRemoteAddress, netip.MustParseAddr("ff02::2"))
	const broadcast = uint32(0xffffffff)

	link := func(name string, layers []windows.GUID, when []condition) rule {
		return rule{name, layers, weightLink, false, when}
	}
	return []rule{
		link("permit DHCP", connect4, udp(68, 67, oneOf(conditionIPRemoteAddress, broadcast))),
		link("permit DHCP", accept4, udp(68, 67)),
		// The computer as a mobile hotspot. Only towards the local network: any program can take port 67.
		link("permit DHCP server", connect4, udp(67, 68, oneOf(conditionIPRemoteAddress, lan4...))),
		link("permit DHCP server", accept4, udp(67, 68)),
		link("permit DHCPv6", connect6, udp(546, 547, dhcpServers6, localLink)),
		link("permit DHCPv6", accept6, udp(546, 547, remoteLink, localLink)),
		link("permit NDP", connect6, neighbour(133, allRouters...)),
		link("permit NDP", accept6, neighbour(134, remoteLink...)),
		link("permit NDP", any6, neighbour(135)),
		link("permit NDP", any6, neighbour(136)),
		link("permit NDP", accept6, neighbour(137, remoteLink...)),
		link("permit MLD", connect6, icmp6(130, 131, 132, 143)),
		link("permit IGMP", connect4, oneOf(conditionIPProtocol, protoIGMP)),
	}
}

func tunRules(tuns []tunAdapter) []rule {
	if len(tuns) == 0 {
		return nil
	}
	var own, from, to []condition
	for _, tun := range tuns {
		own = append(own, condition{conditionIPLocalInterface, tun.luid})
		from = append(from, condition{conditionSourceInterfaceIndex, tun.index})
		to = append(to, condition{conditionDestinationInterfaceIndex, tun.index})
	}
	return []rule{
		{"permit tun", anyOwn, weightTun, false, own},
		{"permit forwarding from tun", forwarded, weightTun, false, from},
		{"permit forwarding to tun", forwarded, weightTun, false, to},
	}
}
