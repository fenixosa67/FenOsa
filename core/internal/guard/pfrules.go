// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"fmt"
	"net/netip"
	"strings"
)

// pfRules writes the rules for macOS. The first one that fits decides, all of them being "quick". The bridge is left out
// on purpose: its packets carry no mark of ours yet, so they stay blocked.
//
// Two peculiarities of pf decide about form and order:
//   - To know the group of a packet, pf looks its socket up, and that can block the kernel for good if it happens for
//     each packet. "keep state" and "flags S/SA" make it happen only for the first one of a connection, and rules that
//     do without the group stand before those that do not.
//   - pf passes over the group silently for anything but whole TCP and UDP packets, and the rule would let everything
//     through. "proto" and a port keep other packets away from it.
func pfRules(settings *settings, tuns []string) string {
	rules := []string{"pass out quick on lo0 all no state"}
	// Before the local network: the DNS server of the Tun may have an address of one.
	for _, tun := range tuns {
		rules = append(rules, "pass out quick on "+tun+" all no state")
	}
	rules = append(rules,
		"pass out quick inet proto udp from any port 68 to any port 67 no state",
		"pass out quick inet6 proto udp from any port 546 to any port 547 no state",
		"pass out quick inet6 proto 58 all icmp6-type { 130 131 132 133 134 135 136 137 143 } no state",
		"pass out quick inet proto 2 from any to 224.0.0.0/4 no state",
	)
	if settings.allowLAN {
		rules = append(rules, pfLAN("inet", lan4)...)
		rules = append(rules, pfLAN("inet6", lan6)...)
	}
	rules = append(rules, pfOwn("", "any port 0:65535")...)
	if settings.apiPort != 0 {
		// The state that an incoming connection leaves lets the answers out.
		rules = append(rules, fmt.Sprintf("pass in quick proto tcp from any to any port %d keep state", settings.apiPort))
	}
	rules = append(rules, "block drop out quick all")
	return strings.Join(rules, "\n") + "\n"
}

// pfLAN opens the local network for everybody, but its name servers only for FenOsa.
func pfLAN(family string, lan []netip.Prefix) []string {
	hosts := "{ " + spaced(lan) + " }"
	dns := hosts + " port { " + spaced(lanDNSPorts) + " }"
	return append(pfOwn(family+" ", dns),
		"block drop out quick "+family+" proto { tcp udp } from any to "+dns,
		"pass out quick "+family+" from any to "+hosts+" no state")
}

// pfOwn lets FenOsa's own sockets through.
func pfOwn(family, target string) []string {
	return []string{
		fmt.Sprintf("pass out quick %sproto tcp from any to %s group %d flags S/SA keep state", family, target, GID),
		fmt.Sprintf("pass out quick %sproto udp from any to %s group %d keep state", family, target, GID),
	}
}

func spaced[T any](list []T) string { return strings.Trim(fmt.Sprint(list), "[]") }
