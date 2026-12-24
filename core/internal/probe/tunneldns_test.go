// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"io"
	"net"
	"net/http"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"github.com/miekg/dns"
	M "github.com/sagernet/sing/common/metadata"
)

func record(t testing.TB, text string) *dns.Msg {
	t.Helper()
	reply := new(dns.Msg)
	if text != "" {
		rr, err := dns.NewRR(text)
		if err != nil {
			t.Fatal(err)
		}
		reply.Answer = []dns.RR{rr}
	}
	return reply
}

// zone knows one name with IPv4, one with IPv6, one with nothing and one whose first query is lost.
func zone(t testing.TB) func(dns.Question) *dns.Msg {
	var lost atomic.Bool
	return func(question dns.Question) *dns.Msg {
		four, six := question.Qtype == dns.TypeA, question.Qtype == dns.TypeAAAA
		switch name := question.Name; {
		case name == "four.fenosa-test.com." && four:
			return record(t, name+" 60 IN A 192.0.2.4")
		case name == "six.fenosa-test.com." && six:
			return record(t, name+" 60 IN AAAA 2001:db8::6")
		case name == "lost.fenosa-test.com.":
			if !lost.Swap(true) {
				return nil
			}
			return record(t, name+" 60 IN A 192.0.2.7")
		case name == "refused.fenosa-test.com.":
			reply := new(dns.Msg)
			reply.Rcode = dns.RcodeNameError
			return reply
		}
		return record(t, "")
	}
}

func TestNamesThroughTheTunnel(t *testing.T) {
	world := newWorld(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { _, _ = io.WriteString(w, "x") }), zone(t))
	var dialed []string
	exit, err := newExit(newTestBox(&tunnel{outbound{tag: "wg", dial: func(ctx context.Context, network string, to M.Socksaddr) (net.Conn, error) {
		if to.Port != 53 {
			dialed = append(dialed, network+" "+to.String())
		}
		return world.dial(ctx, network, to)
	}}}), "wg")
	if err != nil {
		t.Fatal(err)
	}
	dialer, disconnect := exit.connect(t.Context())
	defer disconnect()
	ask := func(address string, limit time.Duration) string {
		ctx, cancel := context.WithTimeout(t.Context(), limit)
		defer cancel()
		dialed = nil
		conn, err := dialer.DialContext(ctx, "tcp4", address)
		if err != nil {
			return err.Error()
		}
		_ = conn.Close()
		return strings.Join(dialed, ",")
	}
	tests := []struct {
		address, want string
		limit         time.Duration
		queries       int32
	}{
		{"192.0.2.1:80", "tcp 192.0.2.1:80", time.Second, 0},
		{"four.fenosa-test.com:80", "tcp 192.0.2.4:80", time.Second, 1},
		{"four.fenosa-test.com:80", "tcp 192.0.2.4:80", time.Second, 0},
		{"six.fenosa-test.com:80", "tcp [2001:db8::6]:80", time.Second, 2},
		{"lost.fenosa-test.com:80", "tcp 192.0.2.7:80", 4 * time.Second, 2},
	}
	for _, test := range tests {
		before := world.queries.Load()
		if got := ask(test.address, test.limit); got != test.want {
			t.Errorf("%s: %s", test.address, got)
		}
		if queries := world.queries.Load() - before; queries != test.queries {
			t.Errorf("%s: %d queries", test.address, queries)
		}
	}
	// The last try for "empty" may be cut off by the time limit, so its reason varies.
	for host, reason := range map[string]string{"refused": "NXDOMAIN", "empty": ""} {
		text := ask(host+".fenosa-test.com:80", 200*time.Millisecond)
		if !strings.HasPrefix(text, "resolve "+host+".fenosa-test.com through the tunnel: ") || !strings.Contains(strings.ToUpper(text), strings.ToUpper(reason)) {
			t.Errorf("%s: %s", host, text)
		}
	}

	// The connected instance has a DNS of its own.
	live, disconnectLive := exit.connect(LiveInstance(t.Context()))
	defer disconnectLive()
	dialed = nil
	conn, err := live.DialContext(t.Context(), "tcp", "four.fenosa-test.com:80")
	if err != nil {
		t.Fatal(err)
	}
	_ = conn.Close()
	if got := strings.Join(dialed, ","); got != "tcp four.fenosa-test.com:80" {
		t.Error(got)
	}
}
