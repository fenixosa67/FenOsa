// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"fmt"
	"net"
	"net/netip"
	"sync"
	"time"

	"github.com/miekg/dns"
	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	boxdns "github.com/sagernet/sing-box/dns"
	"github.com/sagernet/sing-box/dns/transport"
	"github.com/sagernet/sing/common/logger"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
)

// tunnelServers are asked in turn.
var tunnelServers = []M.Socksaddr{M.ParseSocksaddr("1.1.1.1:53"), M.ParseSocksaddr("8.8.8.8:53")}

const (
	tunnelQueryTimeout = 2 * time.Second
	// tunnelRetryPause is for answers and errors that come at once.
	tunnelRetryPause = 100 * time.Millisecond
)

// tunnelNames looks names up on the far side of a tunnel, as the DNS of a running profile does. A tunnel carries only
// addresses, and a test box would ask the DNS of this device for them. A name is looked up once per test.
type tunnelNames struct {
	ctx    context.Context // of the test
	tunnel N.Dialer

	mu    sync.Mutex
	known map[string][]netip.Addr
}

func newTunnelNames(ctx context.Context, tunnel N.Dialer) *tunnelNames {
	return &tunnelNames{ctx: ctx, tunnel: tunnel, known: make(map[string][]netip.Addr)}
}

func (n *tunnelNames) dial(ctx context.Context, _, address string) (net.Conn, error) {
	destination := M.ParseSocksaddr(address)
	if !destination.IsFqdn() {
		return n.tunnel.DialContext(n.ctx, N.NetworkTCP, destination)
	}
	addresses, err := n.addresses(ctx, destination.Fqdn)
	if err != nil {
		return nil, err
	}
	return N.DialSerial(n.ctx, n.tunnel, N.NetworkTCP, destination, addresses)
}

// addresses takes only the deadline from the request.
func (n *tunnelNames) addresses(request context.Context, host string) ([]netip.Addr, error) {
	n.mu.Lock()
	addresses, ok := n.known[host]
	n.mu.Unlock()
	if ok {
		return addresses, nil
	}
	ctx := n.ctx
	if deadline, ok := request.Deadline(); ok {
		var cancel context.CancelFunc
		ctx, cancel = context.WithDeadline(ctx, deadline)
		defer cancel()
	}
	addresses, err := lookup(ctx, n.tunnel, host)
	if err != nil {
		return nil, fmt.Errorf("resolve %s through the tunnel: %w", host, err)
	}
	n.mu.Lock()
	n.known[host] = addresses
	n.mu.Unlock()
	return addresses, nil
}

// lookup tries until ctx ends, because a tunnel that is still coming up loses packets. Only a server that refuses the
// name ends it early.
func lookup(ctx context.Context, tunnel N.Dialer, host string) ([]netip.Addr, error) {
	scope := adapter.NewScope(ctx, logger.NOP())
	defer scope.Close()
	servers := make([]adapter.DNSTransport, len(tunnelServers))
	for i, address := range tunnelServers {
		servers[i] = transport.NewUDPRaw(logger.NOP(), boxdns.NewTransportAdapter(C.DNSTypeUDP, "", nil), tunnel, address)
		if err := servers[i].Start(adapter.StartStateStart, scope); err != nil {
			return nil, err
		}
	}
	err := ctx.Err()
	for try := 0; ctx.Err() == nil; try++ {
		var addresses []netip.Addr
		if addresses, err = askBoth(ctx, servers[try%len(servers)], host); err == nil {
			return addresses, nil
		}
		if _, refused := errors.AsType[boxdns.RcodeError](err); refused {
			break
		}
		select {
		case <-time.After(tunnelRetryPause):
		case <-ctx.Done():
		}
	}
	return nil, err
}

// askBoth asks for IPv6 addresses only if there is no IPv4 one.
func askBoth(ctx context.Context, server adapter.DNSTransport, host string) ([]netip.Addr, error) {
	ctx, cancel := context.WithTimeout(ctx, tunnelQueryTimeout)
	defer cancel()
	for _, kind := range []uint16{dns.TypeA, dns.TypeAAAA} {
		addresses, err := ask(ctx, server, host, kind)
		if err != nil || len(addresses) > 0 {
			return addresses, err
		}
	}
	return nil, fmt.Errorf("no address for %s", host)
}

func ask(ctx context.Context, server adapter.DNSTransport, host string, kind uint16) ([]netip.Addr, error) {
	reply, err := server.Exchange(ctx, new(dns.Msg).SetQuestion(dns.Fqdn(host), kind))
	if err != nil {
		return nil, err
	}
	if reply.Rcode != dns.RcodeSuccess {
		return nil, boxdns.RcodeError(reply.Rcode)
	}
	var addresses []netip.Addr
	for _, record := range reply.Answer {
		switch record := record.(type) {
		case *dns.A:
			addresses = append(addresses, M.AddrFromIP(record.A))
		case *dns.AAAA:
			addresses = append(addresses, M.AddrFromIP(record.AAAA))
		}
	}
	return addresses, nil
}
