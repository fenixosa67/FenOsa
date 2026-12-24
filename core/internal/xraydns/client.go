// FenOsa · 2026-12-23 · GPL-3.0

// Package xraydns gives Xray a DNS client that asks the sing-box instance in this process.
//
// The questions do not go through sing-box's DNS inbound: inbounds start only after the router has loaded its rule sets,
// and the download of a remote rule set may need the very proxy server whose name Xray is asking for. That was a deadlock.
// Asking the DNS router directly is also what the domain_resolver of a sing-box outbound does.
package xraydns

import (
	"context"
	"sync"
	"time"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/common/net"
	dnsfeature "github.com/xtls/xray-core/features/dns"
)

// directTag is the tag of the direct DNS server in the configs that FenOsa builds (DnsDirect in
// include/configs/build/Tags.h).
const directTag = "dns-direct"

// lookupTimeout bounds one lookup.
const lookupTimeout = 5 * time.Second

// BoxProvider returns the service context of the box, or nil while it is not there. It is called for every lookup,
// because Xray is always built before the box that answers it.
type BoxProvider func() context.Context

type client struct {
	box BoxProvider

	directMu sync.Mutex
	direct   adapter.DNSTransport
}

// New returns a client whose lookups go to the dns-direct server of the box.
func New(provider BoxProvider) dnsfeature.Client {
	return &client{box: provider}
}

func (*client) Type() interface{} { return dnsfeature.ClientType() }
func (*client) Start() error      { return nil }
func (*client) Close() error      { return nil }

// LookupIP returns a TTL of 0: Xray's dialer ignores it, and sing-box keeps the cache.
func (c *client) LookupIP(domain string, wanted dnsfeature.IPOption) ([]net.IP, uint32, error) {
	strategy, some := strategyFor(wanted)
	if !some {
		// Not an answer with no addresses: only this error makes the dialer go on to its other family.
		return nil, 0, dnsfeature.ErrEmptyResponse
	}
	box, router, err := c.router()
	if err != nil {
		return nil, 0, err
	}
	addresses, err := router.Lookup(box, domain, adapter.DNSQueryOptions{
		Transport: c.directServer(box),
		Strategy:  strategy,
		Timeout:   lookupTimeout,
	})
	if err != nil {
		return nil, 0, err
	}
	if len(addresses) == 0 {
		return nil, 0, dnsfeature.ErrEmptyResponse
	}
	ips := make([]net.IP, len(addresses))
	for i, address := range addresses {
		// Xray takes an IPv4 address only as four bytes.
		ips[i] = address.Unmap().AsSlice()
	}
	return ips, 0, nil
}

func (c *client) router() (context.Context, adapter.DNSRouter, error) {
	box := c.box()
	if box == nil {
		return nil, nil, E.New("fenosa-dns: sing-box instance is not up yet")
	}
	if err := box.Err(); err != nil {
		return nil, nil, err
	}
	router := service.FromContext[adapter.DNSRouter](box)
	if router == nil {
		return nil, nil, E.New("fenosa-dns: sing-box DNS router is not registered")
	}
	return box, router, nil
}

// directServer remembers the server once it is found. Without one the question follows the DNS rules of the config,
// which is what a user's own DNS section asks for.
func (c *client) directServer(box context.Context) adapter.DNSTransport {
	c.directMu.Lock()
	defer c.directMu.Unlock()
	if c.direct != nil {
		return c.direct
	}
	if servers := service.FromContext[adapter.DNSTransportManager](box); servers != nil {
		if server, found := servers.Transport(directTag); found {
			c.direct = server
		}
	}
	return c.direct
}

func strategyFor(wanted dnsfeature.IPOption) (strategy C.DomainStrategy, some bool) {
	switch {
	case wanted.IPv4Enable && wanted.IPv6Enable:
		// Leaves the choice to route.default_domain_resolver.
		return C.DomainStrategyAsIS, true
	case wanted.IPv4Enable:
		return C.DomainStrategyIPv4Only, true
	case wanted.IPv6Enable:
		return C.DomainStrategyIPv6Only, true
	}
	return C.DomainStrategyAsIS, false
}
