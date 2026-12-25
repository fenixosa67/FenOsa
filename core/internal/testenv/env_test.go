// FenOsa · 2026-12-23 · GPL-3.0

package testenv

import (
	"context"
	"errors"
	"fmt"
	"net"
	"slices"
	"strings"
	"testing"
	"time"

	"FenOsaCore/internal/probe"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/service"
	_ "github.com/xtls/xray-core/app/dispatcher"
	_ "github.com/xtls/xray-core/app/log"
	_ "github.com/xtls/xray-core/app/proxyman/inbound"
	_ "github.com/xtls/xray-core/app/proxyman/outbound"
	_ "github.com/xtls/xray-core/proxy/freedom"
	_ "github.com/xtls/xray-core/proxy/socks"
	_ "github.com/xtls/xray-core/transport/internet/tcp"
)

type fakeBox struct {
	ctx       context.Context
	outbounds outbounds
}

func (b fakeBox) Context() context.Context          { return b.ctx }
func (b fakeBox) Outbound() adapter.OutboundManager { return b.outbounds }

type outbounds struct {
	adapter.OutboundManager
	list []outbound // the first one is the default
}

func (o outbounds) Default() adapter.Outbound { return o.list[0] }

func (o outbounds) Outbound(tag string) (adapter.Outbound, bool) {
	at := slices.IndexFunc(o.list, func(one outbound) bool { return one.tag == tag })
	if at < 0 {
		return nil, false
	}
	return o.list[at], true
}

type outbound struct {
	adapter.Outbound
	tag     string
	through []string
}

func (o outbound) Tag() string            { return o.tag }
func (o outbound) Type() string           { return C.TypeSOCKS }
func (o outbound) Dependencies() []string { return o.through }

func newBox(list ...outbound) fakeBox {
	box := fakeBox{service.ContextWithRegistry(context.Background(), service.NewRegistry()), outbounds{list: list}}
	service.MustRegister[adapter.OutboundManager](box.ctx, box.outbounds)
	return box
}

func freePort(t testing.TB) int {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	return listener.Addr().(*net.TCPAddr).Port
}

func answers(port int) bool {
	conn, err := net.DialTimeout("tcp", fmt.Sprint("127.0.0.1:", port), 300*time.Millisecond)
	if err != nil {
		return false
	}
	_ = conn.Close()
	return true
}

// config listens on one port of 127.0.0.1. Nothing is ever sent through it.
func config(tag string, port int, outbound string) string {
	return fmt.Sprintf(`{"log":{"loglevel":"none"},
	"inbounds":[{"tag":%q,"listen":"127.0.0.1","port":%d,"protocol":"socks"}],
	"outbounds":[{"protocol":%q}]}`, tag, port, outbound)
}

func bridge(port int) string { return config("fenosa-bridge", port, "freedom") }

// As the window writes it for a config that has a listener of its own: with the tag of that one.
func brokenBridge(port int) string { return config("socks", port, "no-such-protocol") }

// routes are what the window's config says of the tag "full".
func routes(port int, configs ...string) probe.XrayProbeRoutes {
	return probe.CollectXrayProbeRoutes(&option.Options{Outbounds: []option.Outbound{{Type: C.TypeSOCKS, Tag: "full", Options: &option.SOCKSOutboundOptions{
		ServerOptions: option.ServerOptions{Server: "127.0.0.1", ServerPort: uint16(port)},
	}}}}, "", configs)
}

func TestCurrent(t *testing.T) {
	tests := []struct {
		name       string
		outbounds  []outbound
		useDefault bool
		want       string
	}{
		{"with a proxy", []outbound{{tag: "direct"}, {tag: "proxy"}}, false, "proxy"},
		{"the default one", []outbound{{tag: "direct"}, {tag: "proxy"}}, true, "direct"},
		{"without a proxy", []outbound{{tag: "exit"}, {tag: "direct"}}, false, "exit"},
	}
	for _, test := range tests {
		env := Current(newBox(test.outbounds...), []string{"a", "b"}, test.useDefault)
		if !slices.Equal(env.Tags, []string{test.want}) {
			t.Errorf("%s: %v", test.name, env.Tags)
		}
		env.Close()
	}
}

func TestPrepare(t *testing.T) {
	generated, complete, broken := freePort(t), freePort(t), freePort(t)
	request := Request{
		NeedXray:        true,
		XrayConfig:      config("in", generated, "freedom"),
		XrayFullConfigs: []string{bridge(complete), brokenBridge(broken)},
		Tags:            []string{"exit", "other"},
	}
	closed := false
	env, err := Prepare(request, nil, func(publish func(context.Context)) (fakeBox, func(), error) {
		if !answers(generated) || !answers(complete) {
			t.Error("the box is built before the Xray instances run")
		}
		box := newBox(outbound{tag: "exit", through: []string{"full"}}, outbound{tag: "full"}, outbound{tag: "other"})
		routes(broken, request.XrayFullConfigs...).Register(box.ctx)
		publish(box.ctx)
		return box, func() {
			closed = true
			if answers(generated) || answers(complete) {
				t.Error("the box is closed before the Xray instances")
			}
		}, nil
	})
	if err != nil {
		t.Fatal(err)
	}
	if !slices.Equal(env.Tags, request.Tags) {
		t.Error(env.Tags)
	}
	failures := service.FromContext[probe.XrayFailures](env.Box.ctx)
	if len(failures) != 1 || failures["exit"] == nil || !strings.Contains(failures["exit"].Error(), "no-such-protocol") {
		t.Error(failures)
	}
	env.Close()
	if !closed {
		t.Error("the box stays open")
	}
}

func TestDefaultOutbound(t *testing.T) {
	env, err := Prepare(Request{Tags: []string{"a"}, UseDefaultOutbound: true}, nil, func(func(context.Context)) (fakeBox, func(), error) {
		return newBox(outbound{tag: "main"}, outbound{tag: "a"}), func() {}, nil
	})
	if err != nil {
		t.Fatal(err)
	}
	defer env.Close()
	if !slices.Equal(env.Tags, []string{"main"}) {
		t.Error(env.Tags)
	}
}

func TestNothingIsLeftBehind(t *testing.T) {
	noBox := errors.New("no box")
	generated, complete, broken := freePort(t), freePort(t), freePort(t)
	good := config("in", generated, "freedom")
	tests := []struct {
		name    string
		request Request
		build   error
		want    string
		closed  bool // the box was there and is closed again
	}{
		{"generated config", Request{NeedXray: true, XrayConfig: "{", XrayFullConfigs: []string{bridge(complete)}}, nil, "unexpected EOF", false},
		{"no bridge", Request{NeedXray: true, XrayConfig: good, XrayFullConfigs: []string{bridge(complete), `{"outbounds":[{"protocol":"no-such-protocol"}]}`}}, nil, "no-such-protocol", false},
		{"box", Request{NeedXray: true, XrayConfig: good, XrayFullConfigs: []string{bridge(complete)}}, noBox, "no box", false},
		{"nobody uses the bridge", Request{NeedXray: true, XrayConfig: good, XrayFullConfigs: []string{bridge(complete), brokenBridge(broken)}, Tags: []string{"other"}}, nil, "no-such-protocol", true},
	}
	for _, test := range tests {
		closed := false
		env, err := Prepare(test.request, nil, func(func(context.Context)) (fakeBox, func(), error) {
			if test.build != nil {
				return fakeBox{}, nil, test.build
			}
			return newBox(outbound{tag: "other"}), func() { closed = true }, nil
		})
		if env != nil || err == nil || !strings.Contains(err.Error(), test.want) {
			t.Errorf("%s: %v", test.name, err)
		}
		if closed != test.closed {
			t.Errorf("%s: box closed: %t", test.name, closed)
		}
		if answers(generated) || answers(complete) {
			t.Errorf("%s: an instance still runs", test.name)
		}
	}
}

func TestPanicWhileBuilding(t *testing.T) {
	port := freePort(t)
	defer func() {
		if recover() == nil || answers(port) {
			t.Error("the instance outlives the panic")
		}
	}()
	_, _ = Prepare(Request{XrayFullConfigs: []string{bridge(port)}}, nil, func(func(context.Context)) (fakeBox, func(), error) {
		panic("bad config")
	})
}
