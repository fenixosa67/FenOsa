// FenOsa · 2026-12-23 · GPL-3.0

package warp

import (
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"encoding/base64"
	"encoding/json"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"log"
	"math/big"
	"net"
	"net/http"
	"net/http/httptest"
	"regexp"
	"slices"
	"strings"
	"sync"
	"testing"
	"time"
)

// cloudflare stands in for the API on this computer. It keeps every request as text.
type cloudflare struct {
	mu       sync.Mutex
	requests []string
	dialed   []string

	address string
	// Hosts to which no connection can be made.
	dead map[string]bool
	// The answer by method and host; the usual one when there is none.
	answers map[string]answer
	peerKey string
}

type answer struct {
	status int
	body   string
}

const wireGuardPeer = "bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo="

func newCloudflare(t *testing.T) *cloudflare {
	t.Helper()
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	template := &x509.Certificate{
		SerialNumber:          big.NewInt(1),
		NotBefore:             time.Now().Add(-time.Hour),
		NotAfter:              time.Now().Add(time.Hour),
		DNSNames:              []string{"one.fenosa-test.com", "two.fenosa-test.com"},
		IsCA:                  true,
		BasicConstraintsValid: true,
	}
	der, err := x509.CreateCertificate(rand.Reader, template, template, &key.PublicKey, key)
	if err != nil {
		t.Fatal(err)
	}
	certificate, err := x509.ParseCertificate(der)
	if err != nil {
		t.Fatal(err)
	}
	public, err := x509.MarshalPKIXPublicKey(&key.PublicKey)
	if err != nil {
		t.Fatal(err)
	}
	c := &cloudflare{
		dead:    map[string]bool{},
		answers: map[string]answer{},
		peerKey: string(pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: public})),
	}
	server := httptest.NewUnstartedServer(c)
	server.EnableHTTP2 = true
	server.Config.ErrorLog = log.New(io.Discard, "", 0)
	server.TLS = &tls.Config{Certificates: []tls.Certificate{{Certificate: [][]byte{der}, PrivateKey: key}}}
	server.StartTLS()
	t.Cleanup(server.Close)
	c.address = server.Listener.Addr().String()

	// Register copies the default transport, so this makes it trust the server.
	transport := http.DefaultTransport.(*http.Transport)
	before := transport.TLSClientConfig
	transport.TLSClientConfig = &tls.Config{RootCAs: x509.NewCertPool()}
	transport.TLSClientConfig.RootCAs.AddCert(certificate)
	t.Cleanup(func() { transport.TLSClientConfig = before })
	return c
}

func (c *cloudflare) dial(ctx context.Context, network, address string) (net.Conn, error) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.dialed = append(c.dialed, address)
	if host, _, _ := net.SplitHostPort(address); c.dead[host] {
		return nil, errors.New("unreachable")
	}
	return new(net.Dialer).DialContext(ctx, network, c.address)
}

func (c *cloudflare) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	body, _ := io.ReadAll(r.Body)
	var headers strings.Builder
	_ = r.Header.Write(&headers)
	c.mu.Lock()
	c.requests = append(c.requests, fmt.Sprintf("%s https://%s%s\n%s\n%s", r.Method, r.Host, r.URL, strings.ReplaceAll(headers.String(), "\r", ""), body))
	reply, special := c.answers[r.Method+" "+r.Host]
	c.mu.Unlock()
	switch {
	case special:
	case r.Method == http.MethodPost:
		reply = answer{200, deviceJSON(wireGuardPeer)}
	default:
		reply = answer{200, deviceJSON(c.peerKey)}
	}
	if reply.status == 0 {
		panic(http.ErrAbortHandler)
	}
	w.WriteHeader(reply.status)
	_, _ = io.WriteString(w, reply.body)
}

func deviceJSON(peerKey string) string {
	peer, _ := json.Marshal(peerKey)
	return `{"id":"made-up-id","token":"made-up-token","account":{"license":"made-up-license"},"config":{"client_id":"AQID",
		"interface":{"addresses":{"v4":"172.16.0.2","v6":"2001:db8::2"}},
		"peers":[{"public_key":` + string(peer) + `,"endpoint":{"host":"engage.fenosa-test.com:2408"}}]}}`
}

var twoHosts = []string{"one.fenosa-test.com", "two.fenosa-test.com"}

func TestRegisterWireGuard(t *testing.T) {
	api := newCloudflare(t)
	got, err := Register(context.Background(), TunnelWireGuard, "", twoHosts, TLSFragmentOptions{}, api.dial)
	if err != nil {
		t.Fatal(err)
	}
	key := keyOf(t, got.PrivateKey)
	if got.DeviceID != "made-up-id" || got.Token != "made-up-token" || got.License != "made-up-license" ||
		got.IPv4 != "172.16.0.2" || got.IPv6 != "2001:db8::2" || got.PeerPublicKey != wireGuardPeer ||
		got.Endpoint != "engage.fenosa-test.com:2408" || !slices.Equal(got.Reserved, []byte{1, 2, 3}) {
		t.Errorf("identity: %+v", got)
	}
	want := regexp.MustCompile(`^POST https://one\.fenosa-test\.com/v0a4471/reg
Accept-Encoding: gzip
Cf-Client-Version: a-6\.35-4471
Content-Length: \d+
Content-Type: application/json; charset=UTF-8
User-Agent: WARP for Android

\{"key":"` + regexp.QuoteMeta(key.publicText()) + `","install_id":"","fcm_token":"",` +
		`"tos":"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d\d:\d\d","model":"PC","serial_number":"[0-9a-f]{16}",` +
		`"key_type":"curve25519","tunnel_type":"wireguard","locale":"en_US"\}$`)
	if len(api.requests) != 1 || !want.MatchString(api.requests[0]) {
		t.Errorf("requests: %q", api.requests)
	}
}

func TestRegisterMASQUE(t *testing.T) {
	api := newCloudflare(t)
	got, err := Register(context.Background(), TunnelMASQUE, "", twoHosts, TLSFragmentOptions{Fragment: true, RecordFragment: true, FallbackDelay: "20ms"}, api.dial)
	if err != nil {
		t.Fatal(err)
	}
	der, err := base64.StdEncoding.DecodeString(got.PrivateKey)
	if err != nil {
		t.Fatal(err)
	}
	private, err := x509.ParseECPrivateKey(der)
	if err != nil {
		t.Fatal(err)
	}
	public, _ := x509.MarshalPKIXPublicKey(&private.PublicKey)
	block, _ := pem.Decode([]byte(api.peerKey))
	if got.Endpoint != masqueEndpoint || got.Reserved != nil || got.PeerPublicKey != base64.StdEncoding.EncodeToString(block.Bytes) {
		t.Errorf("identity: %+v", got)
	}
	want := `PATCH https://one.fenosa-test.com/v0a4471/reg/made-up-id
Accept-Encoding: gzip
Authorization: Bearer made-up-token
Cf-Client-Version: a-6.35-4471
Content-Length: 180
Content-Type: application/json; charset=UTF-8
User-Agent: WARP for Android

{"key":"` + base64.StdEncoding.EncodeToString(public) + `","key_type":"secp256r1","tunnel_type":"masque"}`
	if len(api.requests) != 2 || api.requests[1] != want {
		t.Errorf("requests: %q", api.requests)
	}
}

func TestRegisterTriesNextHost(t *testing.T) {
	const denied = `{"errors":[{"message":"no"},{"message":""},{"message":"never"}]}`
	for _, test := range []struct {
		name string
		dead []string
		// What the first host answers, 0 for a lost connection.
		first *answer
		dials int
		err   string
	}{
		{name: "first unreachable", dead: twoHosts[:1], dials: 2},
		{name: "both unreachable", dead: twoHosts, dials: 2, err: "register device: one.fenosa-test.com: unreachable; two.fenosa-test.com: unreachable"},
		{name: "refused", first: &answer{403, denied}, dials: 2},
		{name: "refused, second dead", dead: twoHosts[1:], first: &answer{403, denied}, dials: 2,
			err: "register device: one.fenosa-test.com: 403 Forbidden: no; never; two.fenosa-test.com: unreachable"},
		{name: "too many", first: &answer{429, denied}, dials: 1, err: "register device: one.fenosa-test.com: rate limited by Cloudflare, try again later"},
		{name: "server error", first: &answer{502, "<html>"}, dials: 1, err: "register device: one.fenosa-test.com: 502 Bad Gateway"},
		{name: "no JSON", first: &answer{200, "<html>"}, dials: 1, err: "register device: one.fenosa-test.com: decode response"},
		{name: "no id", first: &answer{200, "{}"}, dials: 1, err: "register device: missing id or token in response"},
		{name: "lost answer", first: &answer{0, ""}, dials: 1, err: "register device: one.fenosa-test.com: "},
	} {
		t.Run(test.name, func(t *testing.T) {
			api := newCloudflare(t)
			for _, host := range test.dead {
				api.dead[host] = true
			}
			if test.first != nil {
				api.answers["POST "+twoHosts[0]] = *test.first
			}
			_, err := Register(context.Background(), TunnelWireGuard, "", twoHosts, TLSFragmentOptions{}, api.dial)
			if (err == nil) != (test.err == "") || err != nil && !strings.HasPrefix(err.Error(), test.err) {
				t.Errorf("error: %v", err)
			}
			if len(api.dialed) != test.dials {
				t.Errorf("dialed %v", api.dialed)
			}
		})
	}
}

func TestRegisterRejects(t *testing.T) {
	withPeer := deviceJSON
	ed25519PEM := "-----BEGIN PUBLIC KEY-----\nMCowBQYDK2VwAyEAGb9ECWmEzf6FQbrBZ9w7lshQhqowtrbLDFw4rXAxZuE=\n-----END PUBLIC KEY-----\n"
	for _, test := range []struct {
		name, tunnel, proxy string
		fragment            TLSFragmentOptions
		post, patch         string
		err                 string
	}{
		{name: "tunnel", tunnel: "ssh", err: "unknown tunnel type: ssh"},
		{name: "proxy", tunnel: TunnelWireGuard, proxy: "http://%zz", err: "parse proxy: "},
		{name: "delay", tunnel: TunnelWireGuard, fragment: TLSFragmentOptions{Fragment: true, FallbackDelay: "soon"}, err: "parse TLS fragment fallback delay: "},
		{name: "negative delay", tunnel: TunnelWireGuard, fragment: TLSFragmentOptions{RecordFragment: true, FallbackDelay: "-1s"}, err: "invalid TLS fragment fallback delay: -1s"},
		{name: "addresses", tunnel: TunnelWireGuard, post: `{"id":"a","token":"b"}`, err: "invalid response: missing interface addresses"},
		{name: "peer", tunnel: TunnelWireGuard, post: withPeer(""), err: "invalid response: missing peer public key"},
		{name: "client id", tunnel: TunnelWireGuard, post: strings.Replace(withPeer("x"), "AQID", "*", 1), err: "decode client_id: "},
		{name: "enroll", tunnel: TunnelMASQUE, patch: "[]", err: "enroll MASQUE key: decode response: "},
		{name: "not PEM", tunnel: TunnelMASQUE, patch: withPeer("x"), err: "invalid response: peer public key is not PEM"},
		{name: "not ECDSA", tunnel: TunnelMASQUE, patch: withPeer(ed25519PEM), err: "invalid response: peer public key is not ECDSA"},
	} {
		t.Run(test.name, func(t *testing.T) {
			api := newCloudflare(t)
			if test.post != "" {
				api.answers["POST "+twoHosts[0]] = answer{200, test.post}
			}
			if test.patch != "" {
				api.answers["PATCH "+twoHosts[0]] = answer{200, test.patch}
			}
			_, err := Register(context.Background(), test.tunnel, test.proxy, twoHosts, test.fragment, api.dial)
			if err == nil || !strings.HasPrefix(err.Error(), test.err) {
				t.Errorf("error: %v", err)
			}
		})
	}
}

func TestHostList(t *testing.T) {
	for _, test := range []struct{ typed, want []string }{
		{nil, knownHosts},
		{[]string{" ", "https://"}, knownHosts},
		{[]string{" HTTPS://One.test/path?x ", "one.test#a", "http://two.test:8443"}, []string{"one.test", "two.test:8443"}},
	} {
		if got := hostList(test.typed); !slices.Equal(got, test.want) || HostCount(test.typed) != len(test.want) {
			t.Errorf("%q: got %q", test.typed, got)
		}
	}
}
