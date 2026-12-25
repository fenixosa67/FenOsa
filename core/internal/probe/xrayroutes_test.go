// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"errors"
	"net/netip"
	"strings"
	"testing"
	"time"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
)

const (
	slowConfig = `{"inbounds":[
		{"tag":"in-a","listen":"127.0.0.1","port":1001,"protocol":"socks"},
		{"tag":"in-b","listen":"127.0.0.1","port":"1002","protocol":"socks"},
		{"tag":"in-c","listen":"127.0.0.1","port":1003,"protocol":"socks"},
		{"tag":"in-d","listen":"0.0.0.0","port":1004,"protocol":"socks"}],
	"outbounds":[
		{"tag":"a","protocol":"vless","streamSettings":{"network":"kcp","finalmask":{"udp":[{"type":"xdns"}]}}},
		{"tag":"b","protocol":"vless","streamSettings":{"network":"raw","finalmask":{"tcp":[{"type":"fragment"}]},"sockopt":{"dialerProxy":"a"}}},
		{"tag":"c","protocol":"vless"}],
	"routing":{"rules":[
		{"inboundTag":["in-b"],"outboundTag":"b"},
		{"inboundTag":["in-c"],"outboundTag":"c"}]}}`
	fullConfig = `{"inbounds":[{"tag":"fenosa-bridge","listen":"127.0.0.1","port":2001,"protocol":"socks"}],
	"outbounds":[{"tag":"x","protocol":"vless"},{"tag":"y","protocol":"vless","streamSettings":{"network":"kcp","finalmask":{"udp":[{"type":"salamander"}]}}}],
	"routing":{"rules":[{"balancerTag":"any"}]}}`
)

func socks(tag string, port uint16) option.Outbound {
	return option.Outbound{Type: C.TypeSOCKS, Tag: tag, Options: &option.SOCKSOutboundOptions{
		ServerOptions: option.ServerOptions{Server: "127.0.0.1", ServerPort: port},
	}}
}

func TestXrayRoutes(t *testing.T) {
	options := &option.Options{Outbounds: []option.Outbound{socks("a", 1001), socks("b", 1002), socks("c", 1003), socks("d", 1004), socks("full", 2001)}}
	routes := CollectXrayProbeRoutes(options, slowConfig, []string{fullConfig, "broken"})
	bridge := netip.MustParseAddrPort("127.0.0.1:2001")
	want := XrayProbeRoutes{
		"a":    {need: need{10 * time.Second, 30 * time.Second}},
		"b":    {need: need{10 * time.Second, 30 * time.Second}},
		"full": {need: need{request: 10 * time.Second}, fullConfig: bridge},
	}
	if len(routes) != len(want) {
		t.Errorf("%d routes: %+v", len(routes), routes)
	}
	for tag, route := range want {
		if routes[tag] != route {
			t.Errorf("%s: %+v", tag, routes[tag])
		}
	}
	if address, ok := FullConfigBridge(fullConfig); !ok || address != bridge {
		t.Error(address, ok)
	}
}

// The window's inbound goes by the tag of the listener that it stands in for.
func TestXrayRoutesOfTakenListener(t *testing.T) {
	config := strings.Replace(fullConfig, "fenosa-bridge", "socks", 1)
	bridge := netip.MustParseAddrPort("127.0.0.1:2001")
	if address, ok := FullConfigBridge(config); !ok || address != bridge {
		t.Error(address, ok)
	}
	routes := CollectXrayProbeRoutes(&option.Options{Outbounds: []option.Outbound{socks("full", 2001)}}, "", []string{config})
	if want := (xrayRoute{need{request: 10 * time.Second}, bridge}); routes["full"] != want {
		t.Errorf("%+v", routes)
	}
}

func TestMapXrayFailures(t *testing.T) {
	box := newTestBox(&outbound{tag: "exit", through: []string{"full"}}, &outbound{tag: "full"}, &outbound{tag: "other"})
	bridge := netip.MustParseAddrPort("127.0.0.1:2001")
	XrayProbeRoutes{"full": {fullConfig: bridge}}.Register(box.ctx)
	broken := errors.New("broken")
	failures, err := MapXrayFailures(box, []string{"exit", "other"}, map[netip.AddrPort]error{bridge: broken})
	if err != nil || len(failures) != 1 || failures["exit"] != broken {
		t.Error(failures, err)
	}
	if _, err := MapXrayFailures(box, []string{"other"}, map[netip.AddrPort]error{bridge: broken}); err != broken {
		t.Error("the failure is lost:", err)
	}
}
