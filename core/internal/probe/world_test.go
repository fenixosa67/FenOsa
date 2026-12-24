// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"io"
	"log"
	"math/big"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"github.com/miekg/dns"
	"github.com/sagernet/sing-box/adapter"
	M "github.com/sagernet/sing/common/metadata"
	"github.com/sagernet/sing/service"
)

// world stands in for everything behind an exit: its servers answer for every address, and all of them listen on
// 127.0.0.1.
type world struct {
	plain, secure *httptest.Server
	names         net.PacketConn
	queries       atomic.Int32 // DNS queries
}

func newWorld(t testing.TB, pages http.Handler, answer func(dns.Question) *dns.Msg) *world {
	t.Helper()
	w := new(world)
	w.plain = httptest.NewServer(pages)
	t.Cleanup(w.plain.Close)
	w.secure = httptest.NewUnstartedServer(pages)
	w.secure.Config.ErrorLog = log.New(io.Discard, "", 0)
	w.secure.TLS = &tls.Config{Certificates: []tls.Certificate{trustedCertificate()}}
	w.secure.StartTLS()
	t.Cleanup(w.secure.Close)

	names, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	w.names = names
	server := &dns.Server{PacketConn: names, Handler: dns.HandlerFunc(func(out dns.ResponseWriter, query *dns.Msg) {
		w.queries.Add(1)
		if reply := answer(query.Question[0]); reply != nil {
			_ = out.WriteMsg(reply.SetRcode(query, reply.Rcode))
		}
	})}
	go func() { _ = server.ActivateAndServe() }()
	t.Cleanup(func() { _ = names.Close() })
	return w
}

func noNames(dns.Question) *dns.Msg { return nil }

// dial goes to the server that belongs to the port.
func (w *world) dial(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	switch destination.Port {
	case 53:
		return net.DialUDP("udp", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)}, w.names.LocalAddr().(*net.UDPAddr))
	case 443:
		return new(net.Dialer).DialContext(ctx, "tcp", w.secure.Listener.Addr().String())
	}
	return new(net.Dialer).DialContext(ctx, "tcp", w.plain.Listener.Addr().String())
}

// trustedCertificate is valid for the websites that the tests ask, in this process only.
var trustedCertificate = sync.OnceValue(func() tls.Certificate {
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		panic(err)
	}
	template := &x509.Certificate{
		SerialNumber:          big.NewInt(1),
		NotBefore:             time.Now().Add(-time.Hour),
		NotAfter:              time.Now().Add(time.Hour),
		DNSNames:              []string{"www.cloudflare.com", "www.speedtest.net", "*.fenosa-test.com"},
		IsCA:                  true,
		BasicConstraintsValid: true,
	}
	der, err := x509.CreateCertificate(rand.Reader, template, template, &key.PublicKey, key)
	if err != nil {
		panic(err)
	}
	certificate, err := x509.ParseCertificate(der)
	if err != nil {
		panic(err)
	}
	roots := x509.NewCertPool()
	roots.AddCert(certificate)
	_ = os.Setenv("GODEBUG", "x509usefallbackroots=1") // or Windows would ask its own store
	x509.SetFallbackRoots(roots)
	return tls.Certificate{Certificate: [][]byte{der}, PrivateKey: key}
})

// testBox has outbounds and endpoints by tag. Like in a real box, an endpoint is found among the outbounds too.
type testBox struct {
	ctx       context.Context
	outbounds outbounds
}

func (b testBox) Context() context.Context          { return b.ctx }
func (b testBox) Outbound() adapter.OutboundManager { return b.outbounds }

func newTestBox(all ...adapter.Outbound) testBox {
	box := testBox{service.ContextWithRegistry(context.Background(), service.NewRegistry()), outbounds{byTag: make(map[string]adapter.Outbound)}}
	tunnels := endpoints{byTag: make(map[string]adapter.Endpoint)}
	for _, outbound := range all {
		box.outbounds.byTag[outbound.Tag()] = outbound
		if endpoint, ok := outbound.(adapter.Endpoint); ok {
			tunnels.byTag[outbound.Tag()] = endpoint
		}
	}
	service.MustRegister[adapter.OutboundManager](box.ctx, box.outbounds)
	service.MustRegister[adapter.EndpointManager](box.ctx, tunnels)
	return box
}

type outbounds struct {
	adapter.OutboundManager
	byTag map[string]adapter.Outbound
}

func (o outbounds) Outbound(tag string) (adapter.Outbound, bool) {
	outbound, ok := o.byTag[tag]
	return outbound, ok
}

type endpoints struct {
	adapter.EndpointManager
	byTag map[string]adapter.Endpoint
}

func (e endpoints) Get(tag string) (adapter.Endpoint, bool) {
	endpoint, ok := e.byTag[tag]
	return endpoint, ok
}

type outbound struct {
	adapter.Outbound
	tag, kind string
	through   []string
	dial      func(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error)
}

func (o *outbound) Tag() string            { return o.tag }
func (o *outbound) Type() string           { return o.kind }
func (o *outbound) Dependencies() []string { return o.through }
func (o *outbound) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	return o.dial(ctx, network, destination)
}

// tunnel is an endpoint that lets connections wait until it is up.
type tunnel struct{ outbound }

func (t *tunnel) Start(adapter.StartStage, *adapter.Scope) error { return nil }
func (t *tunnel) IsEndpoint()                                    {}

// vpn is an endpoint that refuses connections until it is up.
type vpn struct {
	tunnel
	mu      sync.Mutex
	status  adapter.IKEv2Status
	changed chan struct{}
}

func newVPN(tag string, state string) *vpn {
	return &vpn{
		tunnel:  tunnel{outbound{tag: tag, kind: "ikev2-client"}},
		status:  adapter.IKEv2Status{State: state},
		changed: make(chan struct{}),
	}
}

func (v *vpn) IKEv2Status() adapter.IKEv2Status {
	v.mu.Lock()
	defer v.mu.Unlock()
	return v.status
}

func (v *vpn) StatusUpdated() <-chan struct{} {
	v.mu.Lock()
	defer v.mu.Unlock()
	return v.changed
}

func (v *vpn) become(status adapter.IKEv2Status) {
	v.mu.Lock()
	defer v.mu.Unlock()
	v.status = status
	close(v.changed)
	v.changed = make(chan struct{})
}
