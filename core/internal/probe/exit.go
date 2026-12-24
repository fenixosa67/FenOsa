// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"fmt"
	"iter"
	"net"
	"net/http"
	"sync"
	"time"

	"FenOsaCore/internal/vpnauth"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/protocol/masque"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
	"github.com/sagernet/sing/service"
)

const (
	// handshakeTimeout is for the tunnels that refuse connections until they are up.
	handshakeTimeout = 10 * time.Second
	// tunnelStartup is for the others, which let the first connection wait instead.
	tunnelStartup = 5 * time.Second
)

// exit is the outbound or endpoint that a test goes out through.
type exit struct {
	box      Box
	tag      string
	outbound adapter.Outbound
}

func newExit(box Box, tag string) (*exit, error) {
	outbound, found := box.Outbound().Outbound(tag)
	if !found {
		return nil, fmt.Errorf("no outbound with tag %s found", tag)
	}
	if err := service.FromContext[XrayFailures](box.Context())[tag]; err != nil {
		return nil, err
	}
	return &exit{box, tag, outbound}, nil
}

// chain goes through the outbound and everything that it dials through, each once. Tags that do not exist are left out.
func chain(box Box, tag string) iter.Seq2[string, adapter.Outbound] {
	return func(yield func(string, adapter.Outbound) bool) {
		seen := make(map[string]bool)
		for open := []string{tag}; len(open) > 0; {
			last := len(open) - 1
			hop := open[last]
			open = open[:last]
			if seen[hop] {
				continue
			}
			seen[hop] = true
			outbound, found := box.Outbound().Outbound(hop)
			if !found {
				continue
			}
			if !yield(hop, outbound) {
				return
			}
			open = append(open, outbound.Dependencies()...)
		}
	}
}

// endpoint asks the manager and not for a type: ordinary outbounds like direct have the methods of an endpoint too.
func (e *exit) endpoint(tag string) (adapter.Endpoint, bool) {
	endpoints := service.FromContext[adapter.EndpointManager](e.box.Context())
	if endpoints == nil {
		return nil, false
	}
	return endpoints.Get(tag)
}

// tunnels are the endpoints in the chain.
func (e *exit) tunnels() iter.Seq2[string, adapter.Endpoint] {
	return func(yield func(string, adapter.Endpoint) bool) {
		for tag := range chain(e.box, e.tag) {
			if endpoint, ok := e.endpoint(tag); ok && !yield(tag, endpoint) {
				return
			}
		}
	}
}

// awaitTunnels waits for the handshakes that would make the first connection fail.
func (e *exit) awaitTunnels(ctx context.Context) error {
	ctx, cancel := context.WithTimeout(ctx, handshakeTimeout)
	defer cancel()
	for tag, tunnel := range e.tunnels() {
		if handshake := e.handshake(tag, tunnel); handshake != nil {
			if err := handshake(ctx); err != nil {
				return fmt.Errorf("%s: %w", tunnel.Type(), err)
			}
		}
	}
	return nil
}

// handshake returns the wait for a tunnel that refuses connections until it is up, or nil.
func (e *exit) handshake(tag string, tunnel adapter.Endpoint) func(context.Context) error {
	if masque, ok := tunnel.(*masque.ClientEndpoint); ok {
		return func(ctx context.Context) error {
			if err := masque.WaitReady(ctx); err != nil {
				return fmt.Errorf("handshake: %w", err)
			}
			return nil
		}
	}
	if vpn, err := vpnauth.Resolve(e.box.Context(), tag); err == nil {
		return func(ctx context.Context) error { return awaitVPN(ctx, vpn) }
	}
	return nil
}

func awaitVPN(ctx context.Context, vpn *vpnauth.Endpoint) error {
	for {
		updated := vpn.Updated() // before the status, or a change in between is missed
		status := vpn.Snapshot()
		switch status.State {
		case adapter.OpenVPNStateConnected: // the other protocols use the same words
			return nil
		case adapter.OpenVPNStateError:
			return errors.New(status.Error)
		case adapter.OpenVPNStateAuthPending:
			return errors.New("waiting for authentication")
		}
		select {
		case <-updated:
		case <-ctx.Done():
			if status.Error != "" {
				return fmt.Errorf("handshake: %w: %s", ctx.Err(), status.Error)
			}
			return fmt.Errorf("handshake: %w", ctx.Err())
		}
	}
}

// timeouts returns the limits of the first and of any later request. The first one may have to open DNS tunnels on its
// way, and to wait for the tunnels of a box that has just started (cold).
func (e *exit) timeouts(cold bool, timeout time.Duration) (first, later time.Duration) {
	need := chainNeed(e.box, e.tag)
	later = max(timeout, need.request)
	first = later + need.startup
	if cold {
		for tag, tunnel := range e.tunnels() {
			if e.handshake(tag, tunnel) == nil {
				return first + tunnelStartup, later
			}
		}
	}
	return first, later
}

// connect returns the dialer of one test, and the function that ends the test's connections. The outbound gets the
// context of the test, not that of the request: an outbound may end a connection together with the context it was
// dialed with.
func (e *exit) connect(ctx context.Context) (*dialer, func()) {
	testCtx, cancel := context.WithCancel(ctx)
	d := &dialer{dial: func(_ context.Context, _, address string) (net.Conn, error) {
		return e.outbound.DialContext(testCtx, N.NetworkTCP, M.ParseSocksaddr(address))
	}}
	if _, isTunnel := e.endpoint(e.tag); isTunnel && !isLive(ctx) {
		d.dial = newTunnelNames(testCtx, e.outbound).dial
	}
	return d, func() {
		cancel()
		d.close()
	}
}

// connectPlain leaves names and contexts to the outbound.
func (e *exit) connectPlain() *dialer {
	return &dialer{dial: func(ctx context.Context, network, address string) (net.Conn, error) {
		return e.outbound.DialContext(ctx, network, M.ParseSocksaddr(address))
	}}
}

// dialer remembers its connections. A transport may keep them open after the test, and then they would outlive the box.
type dialer struct {
	dial func(ctx context.Context, network, address string) (net.Conn, error)

	mu     sync.Mutex
	open   []net.Conn
	closed bool
}

func (d *dialer) DialContext(ctx context.Context, network, address string) (net.Conn, error) {
	if !d.keep(nil) {
		return nil, net.ErrClosed
	}
	conn, err := d.dial(ctx, network, address)
	if err != nil {
		return nil, err
	}
	if !d.keep(conn) { // closed in the meantime
		_ = conn.Close()
		return nil, net.ErrClosed
	}
	return conn, nil
}

// keep reports false after close. A nil conn only asks.
func (d *dialer) keep(conn net.Conn) bool {
	d.mu.Lock()
	defer d.mu.Unlock()
	if !d.closed && conn != nil {
		d.open = append(d.open, conn)
	}
	return !d.closed
}

// close does not wait: a proxy may say goodbye to its server first, and that can take long.
func (d *dialer) close() {
	d.mu.Lock()
	open := d.open
	d.open, d.closed = nil, true
	d.mu.Unlock()
	for _, conn := range open {
		go conn.Close()
	}
}

func (d *dialer) client() *http.Client {
	return &http.Client{Transport: &http.Transport{DialContext: d.DialContext}}
}
