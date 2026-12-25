// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"cmp"
	"context"
	"encoding/json"
	"net/netip"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/infra/conf"
)

// A DNS tunnel opens its session with many slow queries. The window allows the same times
// (DnsTunnelStartupAllowanceMs).
const (
	dnsTunnelStartup = 30 * time.Second
	masterDNSStartup = 90 * time.Second
	maskedRequest    = 10 * time.Second
)

// fullConfigTag is the inbound that the window puts in front of a complete Xray config of the user. If the config had a listener for programs, the
// inbound stands in for it and goes by the tag of that one.
const fullConfigTag = "fenosa-bridge"

// need is the time that a way takes: at least request for each request, and startup more for the first one.
type need struct{ request, startup time.Duration }

// then is for tunnels in a row: they start one after the other.
func (n need) then(next need) need {
	return need{max(n.request, next.request), n.startup + next.startup}
}

// or is for ways of which only one is taken, nobody knows which.
func (n need) or(other need) need {
	return need{max(n.request, other.request), max(n.startup, other.startup)}
}

// chainNeed adds up what the outbound and everything that it dials through need.
func chainNeed(box Box, tag string) need {
	routes := service.FromContext[XrayProbeRoutes](box.Context())
	var total need
	for hop, outbound := range chain(box, tag) {
		total = total.then(outboundNeed(outbound)).then(routes[hop].need)
	}
	return total
}

func outboundNeed(outbound adapter.Outbound) need {
	switch outbound.Type() {
	case C.TypeDNSTT:
		return need{startup: dnsTunnelStartup}
	case C.TypeMasterDNS:
		return need{startup: masterDNSStartup}
	}
	return need{}
}

// xrayRoute is what is known of the Xray side of a bridge, a socks inbound on this device.
type xrayRoute struct {
	need
	fullConfig netip.AddrPort // the bridge itself, if a complete config of the user is behind it
}

// XrayProbeRoutes holds the Xray side of the outbounds that lead to a bridge, by their tags.
type XrayProbeRoutes map[string]xrayRoute

// Register makes the routes known to the tests of a box. ctx is the context that the box is created with.
func (r XrayProbeRoutes) Register(ctx context.Context) {
	if len(r) > 0 {
		service.MustRegister(ctx, r)
	}
}

// CollectXrayProbeRoutes finds the outbounds that lead to one of the Xray configs. Each config can run in an instance
// of its own, so only the exact address of a bridge tells them apart.
func CollectXrayProbeRoutes(options *option.Options, xrayConfig string, fullConfigs []string) XrayProbeRoutes {
	known := make(map[netip.AddrPort]xrayRoute)
	for i, config := range append([]string{xrayConfig}, fullConfigs...) {
		for _, bridge := range bridgesOf(config, i > 0) {
			known[bridge.address] = bridge.route
		}
	}
	if len(known) == 0 {
		return nil
	}
	routes := make(XrayProbeRoutes)
	for _, outbound := range options.Outbounds {
		socks, ok := outbound.Options.(*option.SOCKSOutboundOptions)
		if !ok || outbound.Type != C.TypeSOCKS {
			continue
		}
		ip, _ := netip.ParseAddr(socks.Server)
		if route, ok := known[netip.AddrPortFrom(ip.Unmap(), socks.ServerPort)]; ok {
			routes[outbound.Tag] = route
		}
	}
	return routes
}

type bridge struct {
	address netip.AddrPort
	route   xrayRoute
}

type xrayInbound struct {
	Tag, Listen, Protocol string
	Port                  json.RawMessage
}

type xrayOutbound struct {
	Tag, Protocol  string
	StreamSettings conf.StreamConfig
}

type xrayRule struct {
	InboundTag conf.StringList
	conf.RouterRule
}

func (r xrayRule) covers(inbound string) bool {
	return len(r.InboundTag) == 0 || slices.Contains(r.InboundTag, inbound)
}

// bridgesOf lists the bridges of a config which the tests must know about: those that need more time, and the one in
// front of a complete config. In one that is known to be complete, it is the first inbound, whatever its tag.
func bridgesOf(config string, complete bool) []bridge {
	var parsed struct {
		Inbounds  []xrayInbound
		Outbounds []xrayOutbound
		Routing   struct{ Rules []xrayRule }
	}
	if config == "" || json.Unmarshal([]byte(config), &parsed) != nil || len(parsed.Outbounds) == 0 {
		return nil
	}
	ways := newXrayWays(parsed.Outbounds)
	var bridges []bridge
	for i, inbound := range parsed.Inbounds {
		address, ok := inbound.socksOnLoopback()
		if !ok {
			continue
		}
		var route xrayRoute
		if inbound.Tag == fullConfigTag || complete && i == 0 {
			route = xrayRoute{ways.slowest(parsed.Routing.Rules, inbound.Tag), address}
		} else {
			route.need = ways.first(parsed.Routing.Rules, inbound.Tag)
		}
		if route != (xrayRoute{}) {
			bridges = append(bridges, bridge{address, route})
		}
	}
	return bridges
}

func (i xrayInbound) socksOnLoopback() (netip.AddrPort, bool) {
	ip, _ := netip.ParseAddr(i.Listen)
	port, err := strconv.ParseUint(strings.Trim(string(i.Port), `"`), 10, 16)
	if i.Protocol != "socks" || !ip.IsLoopback() || err != nil {
		return netip.AddrPort{}, false
	}
	return netip.AddrPortFrom(ip.Unmap(), uint16(port)), true
}

// xrayWays knows what every outbound of a config needs, and which one it dials through.
type xrayWays struct {
	hops  []need
	next  []string // tags
	byTag map[string]int
}

func newXrayWays(outbounds []xrayOutbound) xrayWays {
	ways := xrayWays{byTag: make(map[string]int)}
	for i, outbound := range outbounds {
		if outbound.Tag != "" {
			ways.byTag[outbound.Tag] = i
		}
		var next string
		if socket := outbound.StreamSettings.SocketSettings; socket != nil {
			next = socket.DialerProxy
		}
		ways.next = append(ways.next, next)
		ways.hops = append(ways.hops, streamNeed(outbound.Protocol, &outbound.StreamSettings))
	}
	return ways
}

func (w xrayWays) through(outbound int) need {
	var total need
	seen := make(map[int]bool)
	for i, ok := outbound, true; ok && !seen[i]; i, ok = w.byTag[w.next[i]] {
		seen[i] = true
		total = total.then(w.hops[i])
	}
	return total
}

// first follows the rules of a config that the window made: the first one for the inbound counts. Without one the
// traffic goes to the first outbound.
func (w xrayWays) first(rules []xrayRule, inbound string) need {
	for _, rule := range rules {
		if outbound, ok := w.byTag[rule.OutboundTag]; ok && rule.covers(inbound) {
			return w.through(outbound)
		}
	}
	return w.through(0)
}

// slowest is for the config of a user. Its rules can depend on the destination, and a balancer chooses when it dials:
// every way that is possible counts.
func (w xrayWays) slowest(rules []xrayRule, inbound string) need {
	slowest := w.through(0)
	for _, rule := range rules {
		if !rule.covers(inbound) {
			continue
		}
		if rule.BalancerTag != "" {
			for i := range w.hops {
				slowest = slowest.or(w.through(i))
			}
			break
		}
		if outbound, ok := w.byTag[rule.OutboundTag]; ok {
			slowest = slowest.or(w.through(outbound))
		}
	}
	return slowest
}

func streamNeed(protocol string, stream *conf.StreamConfig) need {
	if strings.EqualFold(protocol, "wireguard") { // takes the masks for UDP, whatever the network is
		return maskNeed(stream.FinalMask, true)
	}
	network := networkOf(stream)
	own := maskNeed(stream.FinalMask, overUDP(network, stream))
	if network == "xhttp" || network == "splithttp" {
		if download := downloadStream(stream); download != nil {
			return own.or(maskNeed(download.FinalMask, onlyHTTP3(download)))
		}
	}
	return own
}

func networkOf(stream *conf.StreamConfig) string {
	if network := cmp.Or(stream.Method, stream.Network); network != nil {
		return strings.ToLower(string(*network))
	}
	return ""
}

func overUDP(network string, stream *conf.StreamConfig) bool {
	switch network {
	case "mkcp", "kcp", "hysteria":
		return true
	case "masque":
		alpn := alpnOf(stream)
		return !slices.Contains(alpn, "h2") || slices.Contains(alpn, "h3")
	case "xhttp", "splithttp", "xdrive":
		return onlyHTTP3(stream)
	}
	return false
}

func onlyHTTP3(stream *conf.StreamConfig) bool {
	return strings.EqualFold(stream.Security, "tls") && slices.Equal(alpnOf(stream), []string{"h3"})
}

func alpnOf(stream *conf.StreamConfig) []string {
	if stream.TLSSettings == nil || stream.TLSSettings.ALPN == nil {
		return nil
	}
	return *stream.TLSSettings.ALPN
}

// downloadStream returns the settings of the second connection that XHTTP can use for the way back. Settings in extra
// replace all others.
func downloadStream(stream *conf.StreamConfig) *conf.StreamConfig {
	settings := cmp.Or(stream.XHTTPSettings, stream.SplitHTTPSettings)
	if settings == nil {
		return nil
	}
	if settings.Extra != nil {
		var extra conf.SplitHTTPConfig
		if json.Unmarshal(settings.Extra, &extra) != nil {
			return nil
		}
		settings = &extra
	}
	return settings.DownloadSettings
}

func maskNeed(masks *conf.FinalMask, udp bool) need {
	switch {
	case masks == nil:
		return need{}
	case !udp && len(masks.Tcp) > 0:
		return need{request: maskedRequest}
	case !udp || len(masks.Udp) == 0:
		return need{}
	}
	if slices.ContainsFunc(masks.Udp, func(mask conf.Mask) bool { return strings.EqualFold(mask.Type, "xdns") }) {
		return need{request: maskedRequest, startup: dnsTunnelStartup}
	}
	return need{request: maskedRequest}
}
