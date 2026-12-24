// FenOsa · 2026-12-23 · GPL-3.0

package xraydns

import (
	"context"
	"errors"
	"net/netip"
	"testing"
	"time"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing/service"
	dnsfeature "github.com/xtls/xray-core/features/dns"
)

type fakeServer struct{ adapter.DNSTransport }

type fakeServers struct {
	adapter.DNSTransportManager
	asked  int
	server adapter.DNSTransport
}

func (m *fakeServers) Transport(tag string) (adapter.DNSTransport, bool) {
	m.asked++
	return m.server, m.server != nil && tag == "dns-direct"
}

type fakeRouter struct {
	adapter.DNSRouter
	options adapter.DNSQueryOptions
	answer  []netip.Addr
	err     error
}

func (r *fakeRouter) Lookup(_ context.Context, _ string, options adapter.DNSQueryOptions) ([]netip.Addr, error) {
	r.options = options
	return r.answer, r.err
}

func boxOf(router *fakeRouter, servers *fakeServers) context.Context {
	ctx := service.ContextWithRegistry(context.Background(), service.NewRegistry())
	if router != nil {
		service.MustRegister[adapter.DNSRouter](ctx, router)
	}
	if servers != nil {
		service.MustRegister[adapter.DNSTransportManager](ctx, servers)
	}
	return ctx
}

var both = dnsfeature.IPOption{IPv4Enable: true, IPv6Enable: true}

func TestLookupAsksTheDirectServer(t *testing.T) {
	router := &fakeRouter{answer: []netip.Addr{netip.MustParseAddr("::ffff:192.0.2.1"), netip.MustParseAddr("2001:db8::1")}}
	servers := &fakeServers{}
	box := boxOf(router, servers)
	client := New(func() context.Context { return box })

	for _, test := range []struct {
		wanted dnsfeature.IPOption
		want   C.DomainStrategy
	}{
		{both, C.DomainStrategyAsIS},
		{dnsfeature.IPOption{IPv4Enable: true}, C.DomainStrategyIPv4Only},
		{dnsfeature.IPOption{IPv6Enable: true}, C.DomainStrategyIPv6Only},
	} {
		ips, ttl, err := client.LookupIP("a.example", test.wanted)
		if err != nil || ttl != 0 || len(ips) != 2 || len(ips[0]) != 4 || len(ips[1]) != 16 {
			t.Errorf("%+v: %v %d %v", test.wanted, ips, ttl, err)
		}
		if router.options.Strategy != test.want || router.options.Transport != nil || router.options.Timeout != 5*time.Second {
			t.Errorf("%+v: options %+v", test.wanted, router.options)
		}
	}

	// The server is looked for until it is there, and then never again.
	servers.server = &fakeServer{}
	asked := servers.asked
	for range 3 {
		if _, _, err := client.LookupIP("a.example", both); err != nil {
			t.Fatal(err)
		}
		if router.options.Transport != servers.server {
			t.Errorf("the direct server is not used")
		}
	}
	if servers.asked != asked+1 {
		t.Errorf("looked for the server %d times", servers.asked-asked)
	}
}

func TestLookupErrors(t *testing.T) {
	refused := errors.New("refused")
	closed, closeBox := context.WithCancel(boxOf(&fakeRouter{}, nil))
	closeBox()
	for _, test := range []struct {
		name   string
		box    context.Context
		wanted dnsfeature.IPOption
		want   string
	}{
		{"no family", nil, dnsfeature.IPOption{FakeEnable: true}, dnsfeature.ErrEmptyResponse.Error()},
		{"no box", nil, both, "fenosa-dns: sing-box instance is not up yet"},
		{"closed box", closed, both, "context canceled"},
		{"no router", boxOf(nil, nil), both, "fenosa-dns: sing-box DNS router is not registered"},
		{"no addresses", boxOf(&fakeRouter{}, nil), both, dnsfeature.ErrEmptyResponse.Error()},
		{"refused", boxOf(&fakeRouter{err: refused}, nil), both, "refused"},
	} {
		_, _, err := New(func() context.Context { return test.box }).LookupIP("a.example", test.wanted)
		if err == nil || err.Error() != test.want {
			t.Errorf("%s: %v, want %q", test.name, err, test.want)
		}
	}
}
