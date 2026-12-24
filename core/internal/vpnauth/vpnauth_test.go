// FenOsa · 2026-12-23 · GPL-3.0

package vpnauth

import (
	"context"
	"errors"
	"net/netip"
	"reflect"
	"sync"
	"testing"
	"time"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing/service"
)

// manager holds the endpoints of a box that is not there.
type manager struct {
	adapter.EndpointManager
	endpoints []adapter.Endpoint
}

func (m *manager) Endpoints() []adapter.Endpoint { return m.endpoints }

func (m *manager) Get(tag string) (adapter.Endpoint, bool) {
	for _, endpoint := range m.endpoints {
		if endpoint.Tag() == tag {
			return endpoint, true
		}
	}
	return nil, false
}

func boxWith(endpoints ...adapter.Endpoint) context.Context {
	return service.ContextWith[adapter.EndpointManager](context.Background(), &manager{endpoints: endpoints})
}

type plainEndpoint struct {
	adapter.Endpoint
	tag string
}

func (e plainEndpoint) Tag() string { return e.tag }

// state is a status that can change, with the channel that tells about it.
type state[S any] struct {
	mu      sync.Mutex
	status  S
	updated chan struct{}
}

func newState[S any](status S) *state[S] {
	return &state[S]{status: status, updated: make(chan struct{})}
}

func (s *state[S]) get() S {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.status
}

func (s *state[S]) set(status S) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.status = status
	close(s.updated)
	s.updated = make(chan struct{})
}

func (s *state[S]) StatusUpdated() <-chan struct{} {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.updated
}

type fakeOpenVPN struct {
	plainEndpoint
	*state[adapter.OpenVPNStatus]
	answers []any
	refuse  error
}

func (e *fakeOpenVPN) OpenVPNStatus() adapter.OpenVPNStatus { return e.get() }

func (e *fakeOpenVPN) CompleteChallenge(id string, response adapter.OpenVPNChallengeResponse) error {
	e.answers = append(e.answers, id, response)
	return e.refuse
}

func (e *fakeOpenVPN) CancelChallenge(id string) error {
	e.answers = append(e.answers, "cancel "+id)
	return e.refuse
}

type fakeOpenConnect struct {
	plainEndpoint
	*state[adapter.OpenConnectStatus]
	answers []any
	refuse  error
}

func (e *fakeOpenConnect) OpenConnectStatus() adapter.OpenConnectStatus { return e.get() }

func (e *fakeOpenConnect) CompleteAuthChallenge(id string, response adapter.OpenConnectAuthResponse) error {
	e.answers = append(e.answers, id, response)
	return e.refuse
}

func (e *fakeOpenConnect) CancelAuthChallenge(id string) error {
	e.answers = append(e.answers, "cancel "+id)
	return e.refuse
}

type fakeIKEv2 struct {
	plainEndpoint
	*state[adapter.IKEv2Status]
}

func (e *fakeIKEv2) IKEv2Status() adapter.IKEv2Status { return e.get() }

func newOpenVPN(tag string, status adapter.OpenVPNStatus) *fakeOpenVPN {
	return &fakeOpenVPN{plainEndpoint: plainEndpoint{tag: tag}, state: newState(status)}
}

func newOpenConnect(tag string, status adapter.OpenConnectStatus) *fakeOpenConnect {
	return &fakeOpenConnect{plainEndpoint: plainEndpoint{tag: tag}, state: newState(status)}
}

func newIKEv2(tag string, status adapter.IKEv2Status) *fakeIKEv2 {
	return &fakeIKEv2{plainEndpoint{tag: tag}, newState(status)}
}

func TestStatusOfEveryProtocol(t *testing.T) {
	since := time.Unix(1_700_000_000, 0)
	v4 := []netip.Prefix{netip.MustParsePrefix("10.8.0.2/24")}
	dns := []netip.Addr{netip.MustParseAddr("10.8.0.1")}
	for _, test := range []struct {
		name     string
		endpoint adapter.Endpoint
		want     Status
	}{
		{
			"openvpn connected",
			newOpenVPN("a", adapter.OpenVPNStatus{State: "connected", TunnelInfo: &adapter.OpenVPNTunnelInfo{
				Server: "192.0.2.1:1194", Network: "udp", Cipher: "AES-256-GCM", IPv4: v4, DNS: dns, MTU: 1400,
				ConnectedSince: since, SearchDomains: []string{"corp.example"},
			}}),
			Status{
				Tag: "a", State: "connected", Connected: true, IPv4: []string{"10.8.0.2/24"}, DNS: []string{"10.8.0.1"}, MTU: 1400,
				ConnectedSince: 1_700_000_000, Server: "192.0.2.1:1194", Network: "udp", Cipher: "AES-256-GCM",
				SearchDomains: []string{"corp.example"},
			},
		},
		{
			"connected without a tunnel is not connected yet",
			newOpenConnect("a", adapter.OpenConnectStatus{State: "connected"}),
			Status{Tag: "a", State: "connected"},
		},
		{
			"openconnect names its transport",
			newOpenConnect("a", adapter.OpenConnectStatus{State: "connected", TunnelInfo: &adapter.OpenConnectTunnelInfo{Flavor: "anyconnect", Transport: "dtls"}}),
			Status{Tag: "a", State: "connected", Connected: true, Network: "dtls"},
		},
		{
			"refused login",
			newOpenVPN("a", adapter.OpenVPNStatus{State: "error", Error: "openvpn: authentication failed: AUTH_FAILED"}),
			Status{Tag: "a", State: "error", Error: "openvpn: authentication failed: AUTH_FAILED", AuthFailed: true},
		},
		{
			"another failed authentication is no refused login",
			newOpenVPN("a", adapter.OpenVPNStatus{State: "error", Error: "openvpn: tls-crypt-v2 client key authentication failed"}),
			Status{Tag: "a", State: "error", Error: "openvpn: tls-crypt-v2 client key authentication failed"},
		},
		{
			"ikev2 shows why it is still connecting",
			newIKEv2("a", adapter.IKEv2Status{State: "connecting", LastError: "i/o timeout"}),
			Status{Tag: "a", State: "connecting", Error: "i/o timeout"},
		},
		{
			"ikev2 words a refused login its own way",
			newIKEv2("a", adapter.IKEv2Status{State: "error", Error: "x | IKEv2 client authentication failed"}),
			Status{Tag: "a", State: "error", Error: "x | IKEv2 client authentication failed", AuthFailed: true},
		},
		{
			"browser sign-in",
			newOpenConnect("a", adapter.OpenConnectStatus{State: "auth-pending", AuthChallenge: &adapter.OpenConnectAuthChallenge{
				ID: "1", Browser: &adapter.OpenConnectBrowserRequest{FinalURL: "https://idp.example/done"},
			}}),
			Status{Tag: "a", State: "auth-pending", Challenge: &Challenge{EndpointTag: "a", ID: "1", Kind: KindBrowser, URL: "https://idp.example/done"}},
		},
		{
			"form",
			newOpenConnect("a", adapter.OpenConnectStatus{State: "auth-pending", AuthChallenge: &adapter.OpenConnectAuthChallenge{
				ID: "1", Banner: "Hello", Form: &adapter.OpenConnectAuthForm{Fields: []adapter.OpenConnectAuthFormField{
					{SubmissionKey: "0", Name: "group", Kind: "select", Options: []adapter.OpenConnectAuthFormChoice{{Value: "g", Label: "Group"}}},
				}},
			}}),
			Status{Tag: "a", State: "auth-pending", Challenge: &Challenge{EndpointTag: "a", ID: "1", Kind: KindForm, Banner: "Hello", Fields: []Field{
				{SubmissionKey: "0", Name: "group", Kind: "select", Options: []Choice{{Value: "g", Label: "Group"}}},
			}}},
		},
		{
			"credentials have only the second message",
			newOpenVPN("a", adapter.OpenVPNStatus{State: "auth-pending", Challenge: &adapter.OpenVPNChallenge{ID: "1", Kind: "credentials", SecretMessage: "Enter the code", Deadline: since}}),
			Status{Tag: "a", State: "auth-pending", Challenge: &Challenge{EndpointTag: "a", ID: "1", Kind: "credentials", Message: "Enter the code", Deadline: 1_700_000_000}},
		},
	} {
		t.Run(test.name, func(t *testing.T) {
			endpoint, err := Resolve(boxWith(test.endpoint), "a")
			if err != nil {
				t.Fatal(err)
			}
			got := endpoint.Snapshot()
			for _, list := range []*[]string{&got.IPv4, &got.IPv6, &got.DNS, &got.Routes, &got.ExcludedRoutes} {
				if len(*list) == 0 {
					*list = nil
				}
			}
			if !reflect.DeepEqual(*got, test.want) {
				t.Errorf("got  %+v\nwant %+v", *got, test.want)
			}
		})
	}
}

func TestResolveAndTags(t *testing.T) {
	box := boxWith(plainEndpoint{tag: "wg"}, newOpenVPN("z", adapter.OpenVPNStatus{}), newIKEv2("b", adapter.IKEv2Status{}))
	if tags := Tags(box); !reflect.DeepEqual(tags, []string{"b", "z"}) {
		t.Errorf("tags: %q", tags)
	}
	for _, test := range []struct {
		box  context.Context
		tag  string
		want string
	}{
		{context.Background(), "z", "nil endpoint manager"},
		{box, "x", "endpoint not found: x"},
		{box, "wg", "endpoint is not an openvpn/openconnect/ikev2 client: wg"},
	} {
		if _, err := Resolve(test.box, test.tag); err == nil || err.Error() != test.want {
			t.Errorf("%s: %v, want %q", test.tag, err, test.want)
		}
	}
	if tags := Tags(context.Background()); tags != nil {
		t.Errorf("tags without a box: %q", tags)
	}
}

func TestAnswers(t *testing.T) {
	vpn := newOpenVPN("vpn", adapter.OpenVPNStatus{})
	connect := newOpenConnect("oc", adapter.OpenConnectStatus{})
	browser := newOpenConnect("sso", adapter.OpenConnectStatus{AuthChallenge: &adapter.OpenConnectAuthChallenge{ID: "7", Browser: &adapter.OpenConnectBrowserRequest{}}})
	broken := newOpenVPN("broken", adapter.OpenVPNStatus{})
	broken.refuse = errors.New("no such challenge")
	box := boxWith(vpn, connect, browser, broken, newIKEv2("ike", adapter.IKEv2Status{}))

	for _, test := range []struct {
		name string
		err  error
		want string
	}{
		{"openvpn", Submit(box, "vpn", "1", Answer{Username: "u", Password: "p", Secret: "s"}), ""},
		{"openvpn cancel", Cancel(box, "vpn", "1"), ""},
		{"openconnect without values", Submit(box, "oc", "2", Answer{}), ""},
		{"browser", Submit(box, "sso", "7", Answer{}), "openconnect browser (SSO) authentication is not supported"},
		{"an older challenge than the browser's", Submit(box, "sso", "6", Answer{}), ""},
		{"ikev2", Submit(box, "ike", "1", Answer{}), "ikev2 endpoint raises no sign-in challenges: ike"},
		{"ikev2 cancel", Cancel(box, "ike", "1"), "ikev2 endpoint raises no sign-in challenges: ike"},
		{"refused", Submit(box, "broken", "3", Answer{}), "submit challenge 3 on broken: no such challenge"},
		{"refused cancel", Cancel(box, "broken", "3"), "cancel challenge 3 on broken: no such challenge"},
		{"unknown", Cancel(box, "nobody", "3"), "endpoint not found: nobody"},
	} {
		got := ""
		if test.err != nil {
			got = test.err.Error()
		}
		if got != test.want {
			t.Errorf("%s: %q, want %q", test.name, got, test.want)
		}
	}
	if want := []any{"1", adapter.OpenVPNChallengeResponse{Username: "u", Password: "p", Secret: "s"}, "cancel 1"}; !reflect.DeepEqual(vpn.answers, want) {
		t.Errorf("openvpn got %+v", vpn.answers)
	}
	form := connect.answers[1].(adapter.OpenConnectAuthResponse).Form
	if form == nil || form.Values == nil || len(form.Values) != 0 {
		t.Errorf("openconnect got %+v", connect.answers)
	}
}

func TestCollectWaitsForEveryEndpointAtOnce(t *testing.T) {
	slow := newOpenVPN("slow", adapter.OpenVPNStatus{State: "connecting"})
	stuck := newOpenConnect("stuck", adapter.OpenConnectStatus{State: "connecting"})
	time.AfterFunc(30*time.Millisecond, func() { slow.set(adapter.OpenVPNStatus{State: "still connecting"}) })
	time.AfterFunc(60*time.Millisecond, func() { slow.set(adapter.OpenVPNStatus{State: "error", Error: "down"}) })

	start := time.Now()
	got := Collect(context.Background(), boxWith(slow, stuck), []string{"stuck", "nobody", "slow"}, 200*time.Millisecond)
	if took := time.Since(start); took < 190*time.Millisecond || took > time.Second {
		t.Errorf("took %v", took)
	}
	if got[0].State != "connecting" || got[1].Error != "endpoint not found: nobody" || got[1].Tag != "nobody" || got[2].Error != "down" {
		t.Errorf("%+v %+v %+v", got[0], got[1], got[2])
	}
}

func TestAwaitEndsEarly(t *testing.T) {
	asking := newOpenVPN("a", adapter.OpenVPNStatus{State: "auth-pending", Challenge: &adapter.OpenVPNChallenge{}})
	connecting := newOpenVPN("a", adapter.OpenVPNStatus{State: "connecting"})
	cancelled, cancel := context.WithCancel(context.Background())
	cancel()
	for _, test := range []struct {
		name     string
		ctx      context.Context
		endpoint adapter.Endpoint
		timeout  time.Duration
	}{
		{"a question", context.Background(), asking, time.Minute},
		{"no timeout", context.Background(), connecting, 0},
		{"cancelled", cancelled, connecting, time.Minute},
	} {
		endpoint, err := Resolve(boxWith(test.endpoint), "a")
		if err != nil {
			t.Fatal(err)
		}
		start := time.Now()
		if status := Await(test.ctx, endpoint, test.timeout); status == nil {
			t.Errorf("%s: no status", test.name)
		}
		if took := time.Since(start); took > time.Second {
			t.Errorf("%s: took %v", test.name, took)
		}
	}
}
