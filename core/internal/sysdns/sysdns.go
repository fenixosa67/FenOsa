// FenOsa · 2026-12-23 · GPL-3.0

// Package sysdns points the DNS settings of macOS at FenOsa's Tun, and puts them back.
//
// macOS asks the DNS server of each network service through that service's own interface, past the Tun. So every service
// gets an address of the loopback interface as its server, and sing-box answers there. That change survives us, unlike
// the Tun itself: each step is written to a file before it is taken, and the next core undoes what a dead one left.
package sysdns

const (
	// Address is an extra address of lo0: a query for it cannot leave through a network interface.
	Address = "127.0.0.53"
	// InboundTag is the name that FenOsa gives sing-box's DNS inbound on Address.
	InboundTag = "dns-system"
)
