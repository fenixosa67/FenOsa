// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"bufio"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"
)

const (
	telegram = "org.telegram.messenger"
	browser  = "com.android.chrome"
	bank     = "ru.bank"
	feno     = "io.github.fenixosa67.feno"
)

// vpnServer is a SOCKS server that notes which hosts were asked for and answers every request itself.
type vpnServer struct {
	port int
	mu   sync.Mutex
	seen []string
}

func newVPNServer(t *testing.T) *vpnServer {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { listener.Close() })
	s := &vpnServer{port: listener.Addr().(*net.TCPAddr).Port}
	go func() {
		for {
			conn, err := listener.Accept()
			if err != nil {
				return
			}
			go s.serve(conn)
		}
	}()
	return s
}

func (s *vpnServer) serve(conn net.Conn) {
	defer conn.Close()
	_ = conn.SetDeadline(time.Now().Add(10 * time.Second))
	in := bufio.NewReader(conn)
	head := make([]byte, 2)
	if _, err := io.ReadFull(in, head); err != nil {
		return
	}
	_, _ = in.Discard(int(head[1]))
	_, _ = conn.Write([]byte{5, 0})
	ask := make([]byte, 5)
	if _, err := io.ReadFull(in, ask); err != nil {
		return
	}
	host := ""
	switch ask[3] {
	case 1:
		rest := make([]byte, 3)
		_, _ = io.ReadFull(in, rest)
		host = net.IPv4(ask[4], rest[0], rest[1], rest[2]).String()
	case 3:
		name := make([]byte, ask[4])
		_, _ = io.ReadFull(in, name)
		host = string(name)
	}
	_, _ = in.Discard(2)
	_, _ = conn.Write([]byte{5, 0, 0, 1, 127, 0, 0, 1, 0, 1})
	request, err := http.ReadRequest(in)
	if err != nil {
		return
	}
	s.mu.Lock()
	s.seen = append(s.seen, strings.Split(request.Host, ":")[0], host)
	s.mu.Unlock()
	_, _ = io.WriteString(conn, "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n")
}

func (s *vpnServer) saw(host string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	return slices.Contains(s.seen, host)
}

// testPhone stands for Android. The app that asks is whatever the test says.
type testPhone struct {
	app    string
	engine *Engine
	names  sync.Map
	tunnel tunnelOptions
}

func (p *testPhone) OpenTun(options string) (int32, error) {
	_ = json.Unmarshal([]byte(options), &p.tunnel)
	return 0, fmt.Errorf("no tunnel in tests")
}
func (*testPhone) Protect(int32) bool { return true }
func (*testPhone) OwnerOf(int32, string, int32, string, int32) int32 {
	return 10123
}
func (p *testPhone) PackagesOf(int32) string { return p.app }
func (p *testPhone) WatchNetwork(on bool) {
	if on {
		p.engine.NetworkChanged(1)
	}
}
func (*testPhone) Interfaces() string {
	return `[{"index":1,"mtu":1500,"name":"wlan0","addresses":["127.0.0.1/8"],"flags":4163,"kind":"wifi","dns":["127.0.0.1"]}]`
}
func (p *testPhone) Lookup(family int32, host string) (string, error) {
	p.names.Store(host, true)
	if family == 6 {
		return "", nil
	}
	return "127.0.0.1", nil
}

func freePort(t *testing.T) int {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	return listener.Addr().(*net.TCPAddr).Port
}

// ask opens http://host:port/ through the local port of the engine.
func ask(port int, host string, target int) error {
	conn, err := net.DialTimeout("tcp", fmt.Sprintf("127.0.0.1:%d", port), 3*time.Second)
	if err != nil {
		return err
	}
	defer conn.Close()
	_ = conn.SetDeadline(time.Now().Add(5 * time.Second))
	_, _ = conn.Write([]byte{5, 1, 0})
	in := bufio.NewReader(conn)
	_, _ = in.Discard(2)
	_, _ = conn.Write(append(append([]byte{5, 1, 0, 3, byte(len(host))}, host...), byte(target>>8), byte(target)))
	if _, err := in.Discard(10); err != nil {
		return err
	}
	_, _ = fmt.Fprintf(conn, "GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", host)
	_, err = http.ReadResponse(in, nil)
	return err
}

// directly is a web server that stands for all sites without a VPN.
func directly(t *testing.T) (port int, saw func(string) bool) {
	var seen sync.Map
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		seen.Store(strings.Split(r.Host, ":")[0], true)
		w.WriteHeader(http.StatusNoContent)
	}))
	t.Cleanup(server.Close)
	return server.Listener.Addr().(*net.TCPAddr).Port, func(host string) bool { _, ok := seen.Load(host); return ok }
}

type way_ struct{ app, host, want string }

func checkWays(t *testing.T, r request, vpn *vpnServer, ways []way_) {
	t.Helper()
	web, direct := directly(t)
	r.Port = freePort(t)
	p := &testPhone{}
	p.engine = NewEngine(p)
	if err := p.engine.Start(string(mustJSON(r))); err != nil {
		t.Fatal(err)
	}
	defer p.engine.Stop()
	for i, w := range ways {
		p.app = w.app
		host := fmt.Sprintf("n%d.%s", i, w.host)
		err := ask(r.Port, host, web)
		got := toBlock
		switch {
		case direct(host):
			got = toDirect
		case vpn.saw(host):
			got = toProxy
		}
		if got != w.want {
			t.Errorf("%s of %s went to %s, not to %s (%v)", host, w.app, got, w.want, err)
		}
	}
	var log []connection
	if err := json.Unmarshal([]byte(p.engine.Connections()), &log); err != nil || len(log) < len(ways)/2 {
		t.Errorf("the journal: %v, %d lines", err, len(log))
	}
}

func socksServer(port int) *Server {
	return (&Server{Name: "s", Type: "SOCKS"}).setOutbound(object{"type": "socks", "server": "127.0.0.1", "server_port": port})
}

// What the user is told: "Без VPN" wins over everything, for apps and for sites.
func TestWays(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	vpn := newVPNServer(t)
	provider := &Routing{Rules: []Rule{
		{To: toProxy, Suffix: []string{"telegram.test", "both.test"}}, {To: toDirect, Suffix: []string{"ru.test", "work.test"}}, {To: toBlock, Suffix: []string{"ads.test"}},
	}}
	direct := lists{Apps: []string{telegram, bank}, Sites: []string{"domain_suffix:both.test", "domain_suffix:mine.test"}}
	proxy := lists{Apps: []string{telegram, browser}, Sites: []string{"domain_suffix:both.test", "domain_suffix:work.test"}}

	t.Run("all through the VPN", func(t *testing.T) {
		checkWays(t, request{Server: socksServer(vpn.port), Direct: direct, Proxy: proxy, Routing: provider, OwnPackage: feno}, vpn, []way_{
			{telegram, "telegram.test", toDirect}, // on both lists and in the rules of the provider
			{telegram, "any.test", toDirect}, {bank, "any.test", toDirect}, {bank, "telegram.test", toDirect},
			{browser, "any.test", toProxy}, {browser, "both.test", toDirect}, {browser, "mine.test", toDirect}, {browser, "ru.test", toDirect},
			{browser, "ads.test", toBlock}, {"other.app", "any.test", toProxy}, {"other.app", "telegram.test", toProxy},
			{"other.app", "work.test", toProxy}, // the user's site against the provider's "directly"
		})
	})
	t.Run("only what is chosen", func(t *testing.T) {
		checkWays(t, request{Server: socksServer(vpn.port), Direct: direct, Proxy: proxy, Routing: provider, OnlySelected: true, OwnPackage: feno}, vpn, []way_{
			{telegram, "any.test", toDirect}, {browser, "any.test", toProxy}, {browser, "both.test", toDirect}, {"other.app", "any.test", toDirect},
			{browser, "ru.test", toDirect}, // the provider's exceptions hold inside a chosen app
			{"other.app", "work.test", toProxy}, {"other.app", "telegram.test", toProxy}, {bank, "work.test", toDirect},
		})
	})
	t.Run("through Xray", func(t *testing.T) {
		d := readDocument(mustJSON(xrayServer(vpn.port, "x", object{"type": "field", "outboundTag": "direct", "domain": []string{"domain:own.test", "domain:work.test"}})))
		checkWays(t, request{Server: d.Servers[0], Direct: direct, Proxy: proxy, OwnPackage: feno}, vpn, []way_{
			{browser, "work.test", toProxy},
			{browser, "any.test", toProxy}, {browser, "own.test", toDirect}, {browser, "both.test", toDirect}, {telegram, "any.test", toDirect},
		})
	})
}

// The set of a provider that cannot be downloaded must not keep the connection from starting.
func TestSetsDoNotHoldUp(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	vpn := newVPNServer(t)
	routing := &Routing{Rules: []Rule{{To: toDirect, Sets: []string{"geosite-category-ru", "geoip-ru"}}}}
	began := time.Now()
	checkWays(t, request{Server: socksServer(vpn.port), Routing: routing, BlockAds: true}, vpn, []way_{{browser, "any.test", toProxy}})
	if took := time.Since(began); took > 8*time.Second {
		t.Errorf("took %s", took)
	}
}

func TestTunnelApps(t *testing.T) {
	inbound := func(r request) map[string]any {
		t.Helper()
		r.Server, r.OwnPackage, r.LAN = socksServer(1080), feno, true
		text, err := NewEngine(nil).ShowConfig(string(mustJSON(r)))
		if err != nil {
			t.Fatal(err)
		}
		if err := checkConfig([]byte(text)); err != nil {
			t.Fatalf("the core refuses it: %v\n%s", err, text)
		}
		var config struct{ Inbounds []map[string]any }
		_ = json.Unmarshal([]byte(text), &config)
		return config.Inbounds[0]
	}
	both := lists{Apps: []string{telegram, browser}}
	in := inbound(request{Direct: lists{Apps: []string{telegram}}, Proxy: both})
	if fmt.Sprint(in["exclude_package"]) != fmt.Sprint([]string{telegram, feno}) || in["include_package"] != nil {
		t.Errorf("all through the VPN: %v", in)
	}
	in = inbound(request{Direct: lists{Apps: []string{telegram}}, Proxy: both, OnlySelected: true})
	if fmt.Sprint(in["include_package"]) != fmt.Sprint([]string{browser}) || in["exclude_package"] != nil {
		t.Errorf("only what is chosen: %v", in)
	}
	// With sites among the chosen the other apps have to be inside too.
	in = inbound(request{Proxy: lists{Apps: []string{browser}, Sites: []string{"domain_suffix:a.com"}}, OnlySelected: true, IPv6: true})
	if in["include_package"] != nil || fmt.Sprint(in["exclude_package"]) != fmt.Sprint([]string{feno}) {
		t.Errorf("apps and sites: %v", in)
	}
}

// With the home network outside, names still have to be asked inside: the address for that is one of a home network too.
func TestTunnelReachesDNS(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	for _, lan := range []bool{true, false} {
		for _, ipv6 := range []bool{true, false} {
			p := &testPhone{}
			p.engine = NewEngine(p)
			_ = p.engine.Start(string(mustJSON(request{Server: socksServer(1080), LAN: lan, IPv6: ipv6})))
			p.engine.Stop()
			inside := func(address string) bool {
				return slices.ContainsFunc(p.tunnel.Routes, func(route string) bool { return netip.MustParsePrefix(route).Contains(netip.MustParseAddr(address)) })
			}
			if len(p.tunnel.DNS) == 0 || !inside("8.8.8.8") {
				t.Fatalf("home network %v, IPv6 %v: %+v", lan, ipv6, p.tunnel)
			}
			for _, server := range p.tunnel.DNS {
				if !inside(server) {
					t.Errorf("home network %v, IPv6 %v: %s is outside of the tunnel", lan, ipv6, server)
				}
			}
			if inside("192.168.1.1") == lan {
				t.Errorf("home network %v: 192.168.1.1 is on the wrong side", lan)
			}
		}
	}
}

type measured struct {
	mu sync.Mutex
	ms map[int32]int32
}

func (m *measured) Measured(index, ms int32) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.ms[index] = ms
}

func (*measured) Speed(int32, float64, float64) {}

// staged is what a provider sends for "of these servers the best one, or else of those": the first choice is a loopback, and the rules about its
// traffic lead to other balancers. Only the second choice works.
func staged(name, question string, port int) object {
	vpn := object{"address": "127.0.0.1", "port": port}
	return object{"remarks": name, "outbounds": []any{
		object{"tag": "normal", "protocol": "socks", "settings": object{"address": "127.0.0.1", "port": 2}},
		object{"tag": "bypass", "protocol": "socks", "settings": vpn},
		object{"tag": "direct", "protocol": "freedom"},
		object{"tag": "first", "protocol": "loopback", "settings": object{"inboundTag": "normal-stage"}},
		object{"tag": "second", "protocol": "loopback", "settings": object{"inboundTag": "bypass-stage"}},
	}, "observatory": object{"subjectSelector": []string{"first", "normal", "bypass"}, "probeUrl": question, "probeInterval": "10s", "enableConcurrency": true},
		"routing": object{
			"balancers": []any{
				object{"tag": "auto", "selector": []string{"first"}, "strategy": object{"type": "leastPing"}, "fallbackTag": "second"},
				object{"tag": "normal", "selector": []string{"normal"}, "strategy": object{"type": "leastPing"}, "fallbackTag": "second"},
				object{"tag": "bypass", "selector": []string{"bypass"}, "strategy": object{"type": "leastPing"}, "fallbackTag": "bypass"},
			},
			"rules": []any{
				object{"type": "field", "inboundTag": []string{"normal-stage"}, "domain": []string{"geosite:google"}, "outboundTag": "direct"},
				object{"type": "field", "inboundTag": []string{"normal-stage"}, "balancerTag": "normal"},
				object{"type": "field", "inboundTag": []string{"bypass-stage"}, "balancerTag": "bypass"},
				object{"type": "field", "network": "tcp,udp", "balancerTag": "auto"},
			},
		}}
}

func TestStagesOfAProvider(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	vpn := newVPNServer(t)
	server := readDocument(mustJSON(staged("x", "http://192.0.2.1/", vpn.port))).Servers[0]
	if problem := checkServer(server); problem != "" {
		t.Fatal(problem)
	}
	// What an older Feno has saved: the last rule alone. It must not go round in circles.
	var old map[string]any
	_ = json.Unmarshal(server.Xray, &old)
	routing, _ := old["routing"].(map[string]any)
	rules, _ := routing["rules"].([]any)
	if len(rules) != 3 {
		t.Fatalf("%s", server.Xray)
	}
	routing["rules"] = rules[2:]
	outbounds, _ := old["outbounds"].([]any)
	outbounds[0], outbounds[1] = outbounds[1], outbounds[0]
	for name, xray := range map[string]json.RawMessage{"new": server.Xray, "saved": mustJSON(old)} {
		got := &measured{ms: map[int32]int32{}}
		begin := time.Now()
		_ = NewServerTest().Latency(nil, string(mustJSON([]*Server{{Name: name, Xray: xray}})), "http://"+name+".test/", 3000, false, got)
		if got.ms[0] < 1 || time.Since(begin) > 2*time.Second || !vpn.saw(name+".test") {
			t.Errorf("%s: %v after %v", name, got.ms, time.Since(begin))
		}
	}
}

// The observatories sleep in the check and wake only for a server that is silent without them.
func TestLatencyAsksQuietly(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	var asked atomic.Int32
	site := httptest.NewServer(http.HandlerFunc(func(http.ResponseWriter, *http.Request) { asked.Add(1) }))
	defer site.Close()
	vpn := newVPNServer(t)
	choosing := func(fallback string) *Server {
		return readDocument(mustJSON(object{"remarks": fallback, "outbounds": []any{
			object{"tag": "proxy-dead", "protocol": "socks", "settings": object{"address": "127.0.0.1", "port": 2}},
			object{"tag": "proxy-good", "protocol": "socks", "settings": object{"address": "127.0.0.1", "port": vpn.port}},
		}, "observatory": object{"subjectSelector": []string{"proxy-good"}, "probeUrl": site.URL, "probeInterval": "10s"},
			"routing": object{
				"balancers": []any{object{"tag": "best", "selector": []string{"proxy"}, "strategy": object{"type": "leastPing"}, "fallbackTag": fallback}},
				"rules":     []any{object{"type": "field", "network": "tcp,udp", "balancerTag": "best"}},
			}})).Servers[0]
	}
	measure := func(servers ...*Server) map[int32]int32 {
		got := &measured{ms: map[int32]int32{}}
		_ = NewServerTest().Latency(nil, string(mustJSON(servers)), "http://x.test/", 3000, false, got)
		return got.ms
	}
	if ms := measure(choosing("proxy-good"), socksServer(vpn.port)); ms[0] < 1 || ms[1] < 1 || asked.Load() != 0 {
		t.Errorf("%v, asked %d times", ms, asked.Load())
	}
	if ms := measure(choosing("proxy-dead"), socksServer(vpn.port), socksServer(1)); len(ms) != 3 || ms[0] < 1 || ms[1] < 1 || ms[2] != 0 {
		t.Errorf("the best server is not the first: %v", ms)
	}
}

func TestSpeedCurrentLifetime(t *testing.T) {
	e := NewEngine(nil)
	if e.CurrentSpeedTest() != nil {
		t.Fatal("no active exit")
	}
	ctx, cancel := context.WithCancel(t.Context())
	defer cancel()
	e.running = &running{ctx: ctx}
	first := e.CurrentSpeedTest()
	if first == nil || first.current != e.running {
		t.Fatal("active exit not reused")
	}
	first.Cancel()
	if ctx.Err() != nil {
		t.Fatal("test stopped the VPN")
	}
	second := e.CurrentSpeedTest()
	cancel()
	if second.ctx.Err() == nil || e.CurrentSpeedTest() != nil {
		t.Fatal("test outlived its VPN connection")
	}
}

func TestMegabits(t *testing.T) {
	for text, want := range map[string]float64{"12.50Mbps": 12.5, "1.50Gbps": 1500, "500.00Kbps": 0.5, "": 0, "N/A": 0} {
		if got := megabits(text); got != want {
			t.Errorf("%q: %v", text, got)
		}
	}
}

func TestLatency(t *testing.T) {
	vpn := newVPNServer(t)
	xray := readDocument(mustJSON(xrayServer(vpn.port, "x"))).Servers[0]
	broken := (&Server{Name: "broken"}).setOutbound(object{"type": "vless", "server": "a", "server_port": 1, "uuid": "x", "flow": "nonsense"})
	servers := []*Server{socksServer(vpn.port), xray, socksServer(1), broken}
	got := &measured{ms: map[int32]int32{}}
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	// It has to work beside a connection.
	p := &testPhone{}
	p.engine = NewEngine(p)
	if err := p.engine.Start(string(mustJSON(request{Server: socksServer(vpn.port), Port: freePort(t)}))); err != nil {
		t.Fatal(err)
	}
	defer p.engine.Stop()
	if ms, err := p.engine.Ping("http://192.0.2.1/generate_204", 3000); err != nil || ms < 1 {
		t.Errorf("the connection itself: %d, %v", ms, err)
	}
	if err := NewServerTest().Latency(p, string(mustJSON(servers)), "http://192.0.2.1/generate_204", 3000, false, got); err != nil && err.Error() != "context canceled" {
		t.Fatal(err)
	}
	if len(got.ms) != 4 || got.ms[0] < 1 || got.ms[1] < 1 || got.ms[2] != 0 || got.ms[3] != 0 {
		t.Errorf("%v", got.ms)
	}
}

func TestSubscription(t *testing.T) {
	var headers http.Header
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		headers = r.Header
		switch r.URL.Path {
		case "/page":
			_, _ = io.WriteString(w, "<!DOCTYPE html><html></html>")
		case "/limit":
			w.Header().Set("x-hwid-max-devices-reached", "true")
		case "/away":
			http.Redirect(w, r, "http://192.0.2.1/x", http.StatusFound)
		case "/none":
			w.WriteHeader(http.StatusNotFound)
		default:
			w.Header().Set("profile-title", "Имя")
			w.Header().Set("subscription-userinfo", "upload=5; download=5; total=100; expire=0")
			w.Header().Set("routing", "happ://routing/add/"+pack(object{"DirectSites": []string{"domain:a.ru"}}))
			_, _ = io.WriteString(w, "socks://a.example.com:1080#1\n")
		}
	}))
	defer server.Close()
	fetch := func(path string) (a answer) {
		a.document = &document{}
		if err := json.Unmarshal([]byte(NewEngine(nil).FetchSubscription(server.URL+path, `{"User-Agent":"FenOsa/1.1.0","x-hwid":"abc"}`, false)), &a); err != nil {
			t.Fatal(err)
		}
		return a
	}
	if a := fetch("/"); a.Error != "" || len(a.Servers) != 1 || a.Total != 100 || a.Routing == nil || a.Title != "Имя" {
		t.Errorf("%s", mustJSON(a))
	}
	if headers.Get("User-Agent") != "FenOsa/1.1.0" || headers.Get("x-hwid") != "abc" {
		t.Errorf("%v", headers)
	}
	for _, path := range []string{"/page", "/limit", "/away", "/none"} {
		if a := fetch(path); a.Error == "" || strings.Contains(a.Error, server.URL) || len(a.Servers) != 0 {
			t.Errorf("%s: %q", path, a.Error)
		}
	}
	if text := NewEngine(nil).FetchSubscription("http://example.com/secret", "{}", false); !strings.Contains(text, "не защищена") || strings.Contains(text, "secret") {
		t.Error(text)
	}
}

// A provider that serves only the apps it knows by name, and answers the others as if it were broken.
func TestKnownNames(t *testing.T) {
	var asked []string
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		app, _, _ := strings.Cut(r.UserAgent(), "/")
		asked = append(asked, app)
		switch {
		case r.URL.Path == "/open", r.URL.Path == "/incy" && app == "INCY" && r.Header.Get("x-hwid") == "abc", r.URL.Path == "/happ" && app == "Happ":
			_, _ = io.WriteString(w, "socks://a.example.com:1080#1\n")
		case r.URL.Path == "/placeholder" && app == "FenOsa":
			_, _ = io.WriteString(w, "vless://00000000-0000-0000-0000-000000000000@0.0.0.0:1?type=tcp#unsupported\n")
		case r.URL.Path == "/placeholder" && app == "INCY":
			_, _ = io.WriteString(w, "vless://00000000-0000-0000-0000-000000000000@0.0.0.0:1?type=tcp#unsupported\n")
		case r.URL.Path == "/placeholder" && app == "Happ":
			_, _ = io.WriteString(w, "socks://a.example.com:1080#1\n")
		case r.URL.Path == "/full" && app == "INCY":
			w.Header().Set("x-hwid-max-devices-reached", "true")
		case r.URL.Path == "/busy":
			w.WriteHeader(http.StatusTooManyRequests)
		default:
			w.WriteHeader(http.StatusBadGateway)
		}
	}))
	defer server.Close()
	for _, c := range []struct {
		path, device, asked, problem string
	}{
		{"/open", "abc", "FenOsa", ""},
		{"/incy", "abc", "FenOsa INCY", ""},
		{"/happ", "abc", "FenOsa INCY Happ", ""},
		{"/placeholder", "abc", "FenOsa INCY Happ", ""},
		{"/full", "abc", "FenOsa INCY", "предел устройств"},
		{"/busy", "abc", "FenOsa", "429"},
		{"/broken", "abc", "FenOsa INCY Happ", "ошибкой 502."},
		{"/incy", "", "FenOsa INCY Happ", "нужен ID устройства"},
	} {
		asked = nil
		a := answer{document: &document{}}
		headers := string(mustJSON(map[string]string{"User-Agent": "FenOsa/1.2.0", "x-hwid": c.device}))
		if err := json.Unmarshal([]byte(NewEngine(nil).FetchSubscription(server.URL+c.path, headers, false)), &a); err != nil {
			t.Fatal(err)
		}
		if strings.Join(asked, " ") != c.asked || (a.Error == "") != (c.problem == "") || !strings.Contains(a.Error, c.problem) || (len(a.Servers) == 1) != (c.problem == "") {
			t.Errorf("%s: asked %v, %q, %d servers", c.path, asked, a.Error, len(a.Servers))
		}
	}
}

func TestDownload(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, "hello") }))
	defer server.Close()
	path := filepath.Join(t.TempDir(), "f")
	const sha = "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"
	if err := NewEngine(nil).Download(server.URL, path, sha, false, nil); err != nil {
		t.Error(err)
	}
	if err := NewEngine(nil).Download(server.URL, path, strings.Repeat("0", 64), false, nil); err == nil {
		t.Error("a file with another checksum must not stay")
	}
}

func TestLatest(t *testing.T) {
	release := "/download/v1.2.3/SHA256SUMS"
	away := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { _, _ = io.WriteString(w, "sums") }))
	defer away.Close()
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/latest/download/SHA256SUMS":
			http.Redirect(w, r, release, http.StatusFound)
		case "/download/v1.2.3/SHA256SUMS": // GitHub sends on to where it keeps the files
			http.Redirect(w, r, "/kept/download/v9.9.9/SHA256SUMS", http.StatusFound)
		case "/renamed/latest/download/SHA256SUMS": // the repository has another name now
			http.Redirect(w, r, "/renamed/download/v1.2.4/SHA256SUMS", http.StatusFound)
		case "/renamed/download/v1.2.4/SHA256SUMS":
			_, _ = io.WriteString(w, "sums")
		case "/kept/download/v9.9.9/SHA256SUMS", "/login":
			_, _ = io.WriteString(w, "sums")
		default:
			http.NotFound(w, r)
		}
	}))
	defer server.Close()
	if text, err := NewEngine(nil).Latest(server.URL, false); err != nil || text != "v1.2.3\nsums" {
		t.Errorf("%q, %v", text, err)
	}
	release = "/renamed/latest/download/SHA256SUMS"
	if text, err := NewEngine(nil).Latest(server.URL, false); err != nil || text != "v1.2.4\nsums" {
		t.Errorf("renamed: %q, %v", text, err)
	}
	for _, elsewhere := range []string{"/login", "/download/v1/2/SHA256SUMS", "/nothing", away.URL + "/download/v1.2.3/SHA256SUMS"} {
		release = elsewhere
		if text, err := NewEngine(nil).Latest(server.URL, false); err == nil {
			t.Errorf("%s: %q", elsewhere, text)
		}
	}
}

// Where the provider cannot be reached directly, the running connection helps.
func TestFetchThroughServer(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	vpn := newVPNServer(t)
	engine := NewEngine(nil)
	if _, err := engine.Latest("http://unknown.invalid", false); err == nil {
		t.Error("an unknown host answered without a connection")
	}
	if err := engine.Start(string(mustJSON(request{Server: socksServer(vpn.port), Port: freePort(t)}))); err != nil {
		t.Fatal(err)
	}
	defer engine.Stop()
	if _, err := engine.Latest("http://unknown.invalid", false); err == nil || !strings.Contains(err.Error(), "204") || !vpn.saw("unknown.invalid") {
		t.Errorf("%v, %v", err, vpn.seen)
	}
}
