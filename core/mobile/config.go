// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"encoding/json"
	"errors"
	"fmt"
	"net/url"
	"slices"
	"strings"
	"time"
)

const (
	proxyTag  = "proxy"
	directTag = "direct"

	remoteDNS = "dns-remote"
	directDNS = "dns-direct"

	defaultDNS = "https://8.8.8.8/dns-query"

	defaultMTU  = 1500
	defaultIdle = 300 // seconds, as both cores have it
)

// lists are the apps and the sites of one page.
type lists struct {
	Apps  []string `json:"apps"`  // names of packages
	Sites []string `json:"sites"` // as site() writes them
}

// request is all that a connection depends on.
type request struct {
	Server       *Server  `json:"server"`
	OnlySelected bool     `json:"onlySelected"` // what is on no list goes past the server
	Direct       lists    `json:"direct"`       // the page "Без VPN"
	Proxy        lists    `json:"proxy"`        // the page "Через VPN"
	Routing      *Routing `json:"routing"`      // of the provider, for the whole subscription
	OwnPackage   string   `json:"ownPackage"`
	BlockAds     bool     `json:"blockAds"`
	IPv6         bool     `json:"ipv6"`
	LAN          bool     `json:"lan"` // the home network goes past the tunnel
	DNS          string   `json:"dns"`
	Mozilla      bool     `json:"mozilla"` // the certificates of an old phone are out of date
	Port         int      `json:"port"`    // a local proxy instead of the tunnel, for tests

	// The page "Производительность". 0: no limit for the first three, and the usual value for the others.
	Memory  int  `json:"memory"` // a soft limit in MiB
	TCP     int  `json:"tcp"`    // connections at once
	UDP     int  `json:"udp"`
	Idle    int  `json:"idle"` // the seconds after which a silent connection is closed
	MTU     int  `json:"mtu"`
	NoSniff bool `json:"noSniff"`
}

// idle is 0 for the usual time: then every protocol keeps to its own.
func (r *request) idle() time.Duration {
	if r.Idle == defaultIdle {
		return 0
	}
	return time.Duration(r.Idle) * time.Second
}

// bridge is the way from sing-box into Xray: a local proxy that asks for a password, so that no other app can use it.
type bridge struct {
	port           int
	user, password string
}

func (b *bridge) outbound() object {
	return object{"type": "socks", "server": "127.0.0.1", "server_port": b.port, "username": b.user, "password": b.password}
}

func (b *bridge) inbound() object {
	return object{"tag": "in", "listen": "127.0.0.1", "port": b.port, "protocol": "socks", "settings": object{
		"auth": "password", "accounts": []any{object{"user": b.user, "pass": b.password}}, "udp": true, "ip": "127.0.0.1",
	}}
}

// xrayConfig puts the outbounds of a server behind the bridge.
func xrayConfig(server *Server, b *bridge, idle time.Duration) (string, error) {
	config := object{}
	if strings.HasPrefix(strings.TrimSpace(string(server.Xray)), "[") {
		config["outbounds"] = server.Xray
	} else if err := json.Unmarshal(server.Xray, &config); err != nil {
		return "", err
	}
	var outbounds []map[string]any
	if err := json.Unmarshal(mustJSON(config["outbounds"]), &outbounds); err != nil {
		return "", err
	}
	for _, outbound := range outbounds {
		upgradeOutbound(outbound)
	}
	breakLoops(config, outbounds)
	config["outbounds"] = outbounds
	config["log"] = object{"loglevel": "warning", "access": "none"}
	config["inbounds"] = []any{b.inbound()}
	if idle > 0 {
		config["policy"] = object{"levels": object{"0": object{"connIdle": int(idle.Seconds())}}}
	}
	return string(mustJSON(config)), nil
}

// breakLoops closes every loopback without a rule for what it brings: that would come back to it for ever, and the phone would run hot. Lists
// that were loaded before version 1.3.0 have them. What had the loopback for its second choice takes the first server then.
func breakLoops(config object, outbounds []map[string]any) {
	routing, _ := config["routing"].(map[string]any)
	rules, _ := routing["rules"].([]any)
	closed := make(map[string]bool)
	for _, outbound := range outbounds {
		tag := textOf(dig(outbound, "settings", "inboundTag"))
		if textOf(outbound["protocol"]) != "loopback" || slices.ContainsFunc(rules, func(rule any) bool { return slices.Contains(textsOf(dig(rule, "inboundTag")), tag) }) {
			continue
		}
		outbound["protocol"] = "blackhole"
		delete(outbound, "settings")
		closed[textOf(outbound["tag"])] = true
	}
	balancers, _ := routing["balancers"].([]any)
	for _, item := range balancers {
		if balancer, _ := item.(map[string]any); closed[textOf(balancer["fallbackTag"])] {
			balancer["fallbackTag"] = outbounds[0]["tag"]
		}
	}
}

// way returns the outbound or the endpoint of a server.
func way(server *Server, tag string, b *bridge) (outbound, endpoint object, err error) {
	switch {
	case server == nil:
		return nil, nil, errors.New("сервер не выбран")
	case len(server.Xray) > 0:
		outbound = b.outbound()
	case len(server.Endpoint) > 0:
		err = json.Unmarshal(server.Endpoint, &endpoint)
	case len(server.Outbound) > 0:
		err = json.Unmarshal(server.Outbound, &outbound)
	default:
		err = errors.New("в сервере нет настроек")
	}
	if err != nil {
		return nil, nil, err
	}
	for _, part := range []object{outbound, endpoint} {
		if part != nil {
			part["tag"] = tag
		}
	}
	return outbound, endpoint, nil
}

func dnsServer(address string) (object, error) {
	if address == "" {
		address = defaultDNS
	}
	if !strings.Contains(address, "://") {
		address = "udp://" + address
	}
	at, err := url.Parse(address)
	if err != nil || at.Hostname() == "" {
		return nil, errors.New("адрес DNS записан с ошибкой")
	}
	server := object{"type": at.Scheme, "server": at.Hostname()}
	if port := flexible(at.Port()).number(); port > 0 {
		server["server_port"] = port
	}
	switch at.Scheme {
	case "udp", "tcp", "tls", "quic":
	case "https", "h3":
		if at.Path != "" && at.Path != "/" {
			server["path"] = at.Path
		}
	default:
		return nil, fmt.Errorf("неизвестный вид DNS «%s»", at.Scheme)
	}
	return server, nil
}

// builder writes the configuration of sing-box. The lists of the user and the rules of the provider work together, in the order
// that include/routing/PersonalRules.h has for computers: "Без VPN", the sites of "Через VPN", the provider, the apps of "Через VPN".
type builder struct {
	request  *request
	bridge   *bridge
	emptySet string // a file with a set without rules: the core starts with it and downloads the real one meanwhile
	sets     []string
	rules    []object
	dnsRules []object
}

func (b *builder) use(set string) {
	if !slices.Contains(b.sets, set) {
		b.sets = append(b.sets, set)
	}
}

func (b *builder) send(rule *Rule) {
	for _, set := range rule.Sets {
		b.use(set)
	}
	for _, match := range rule.matches() {
		if rule.To == toBlock {
			match["action"] = "reject"
		} else {
			match["action"], match["outbound"] = "route", rule.To
		}
		b.rules = append(b.rules, match)
	}
	for _, match := range rule.siteMatches() {
		switch rule.To {
		case toBlock:
			match["action"] = "reject"
		case toDirect:
			match["action"], match["server"] = "route", directDNS
		default:
			match["action"], match["server"] = "route", remoteDNS
		}
		b.dnsRules = append(b.dnsRules, match)
	}
}

func (b *builder) sendApps(apps []string, to string) {
	if len(apps) > 0 {
		b.rules = append(b.rules, object{"package_name": apps, "action": "route", "outbound": to})
	}
}

func without(apps, others []string) []string {
	return slices.DeleteFunc(slices.Clone(apps), func(app string) bool { return slices.Contains(others, app) })
}

// providerRules are those of the server and then those of the subscription.
func (b *builder) providerRules() []Rule {
	rules := slices.Clone(b.request.Server.Rules)
	if b.request.Routing != nil {
		rules = append(rules, b.request.Routing.Rules...)
	}
	return rules
}

// tunnelApps says which apps the system lets into the tunnel: only the included ones, or all but the excluded ones.
// An app of the page "Без VPN" never gets in, so nothing of it can leave through the server.
func (b *builder) tunnelApps() (include, exclude []string) {
	r := b.request
	proxied := without(r.Proxy.Apps, r.Direct.Apps)
	sites := len(r.Proxy.Sites) > 0 || slices.ContainsFunc(b.providerRules(), func(rule Rule) bool { return rule.To == toProxy })
	if r.OnlySelected && !sites && len(proxied) > 0 {
		return without(proxied, []string{r.OwnPackage}), nil
	}
	exclude = slices.Clone(r.Direct.Apps)
	if r.OwnPackage != "" && !slices.Contains(exclude, r.OwnPackage) {
		exclude = append(exclude, r.OwnPackage)
	}
	return nil, exclude
}

var homeNetworks = []string{"10.0.0.0/8", "169.254.0.0/16", "172.16.0.0/12", "192.168.0.0/16", "224.0.0.0/4", "fc00::/7", "fe80::/10", "ff00::/8"}

// inbound also has the time after which UDP is over, which has no end of its own.
func (b *builder) inbound() object {
	in := b.entrance()
	if idle := b.request.idle(); idle > 0 {
		in["udp_timeout"] = idle.String()
	}
	return in
}

func (b *builder) entrance() object {
	r := b.request
	if r.Port > 0 {
		return object{"type": "mixed", "tag": "in", "listen": "127.0.0.1", "listen_port": r.Port}
	}
	tunnel := object{"type": "tun", "tag": "in", "mtu": defaultMTU, "auto_route": true, "address": []string{"172.19.0.1/30"}}
	if r.MTU > 0 {
		tunnel["mtu"] = r.MTU
	}
	if r.IPv6 {
		tunnel["address"] = []string{"172.19.0.1/30", "fdfe:dcba:9876::1/126"}
	}
	if r.LAN {
		networks := homeNetworks
		if !r.IPv6 {
			networks = networks[:5]
		}
		tunnel["route_exclude_address"] = networks
	}
	include, exclude := b.tunnelApps()
	if len(include) > 0 {
		tunnel["include_package"] = include
	} else if len(exclude) > 0 {
		tunnel["exclude_package"] = exclude
	}
	return tunnel
}

func (b *builder) build() (string, error) {
	r := b.request
	outbound, endpoint, err := way(r.Server, proxyTag, b.bridge)
	if err != nil {
		return "", err
	}
	remote, err := dnsServer(r.DNS)
	if err != nil {
		return "", err
	}
	remote["tag"], remote["detour"], remote["domain_resolver"] = remoteDNS, proxyTag, directDNS

	b.rules = []object{{"action": "sniff"}, {"protocol": "dns", "action": "hijack-dns"}}
	if r.NoSniff { // without a look inside, a question for DNS is known by its port alone
		b.rules = []object{{"port": 53, "action": "hijack-dns"}}
	}
	b.dnsRules = []object{{"domain_suffix": []string{"lan", "local", "home.arpa", "internal"}, "action": "route", "server": directDNS}}
	if r.BlockAds {
		b.use(adblockSet)
		b.rules = append(b.rules, object{"rule_set": adblockSet, "action": "reject"})
		b.dnsRules = append(b.dnsRules, object{"rule_set": adblockSet, "action": "reject"})
	}
	b.sendApps(r.Direct.Apps, directTag)
	own := ownRule(toDirect, r.Direct.Sites)
	b.send(&own)
	chosen := ownRule(toProxy, r.Proxy.Sites)
	b.send(&chosen)
	for _, rule := range b.providerRules() {
		b.send(&rule)
	}
	b.sendApps(without(r.Proxy.Apps, r.Direct.Apps), proxyTag)
	if r.LAN {
		b.rules = append(b.rules, object{"ip_is_private": true, "action": "route", "outbound": directTag})
	}

	final := proxyTag
	if r.OnlySelected {
		final = directTag
		// With a list of apps for the tunnel only those are inside.
		if include, _ := b.tunnelApps(); len(include) > 0 {
			final = proxyTag
		}
	}
	strategy := "ipv4_only"
	if r.IPv6 {
		strategy = "prefer_ipv4"
	}

	outbounds := []object{{"type": "direct", "tag": directTag}}
	config := object{
		"log": object{"level": "warn", "timestamp": false},
		"dns": object{
			"servers":  []object{remote, {"type": "local", "tag": directDNS}},
			"rules":    b.dnsRules,
			"final":    remoteDNS,
			"strategy": strategy,
		},
		"inbounds": []object{b.inbound()},
		"route": object{
			"rules": b.rules, "rule_set": b.ruleSets(), "final": final, "auto_detect_interface": r.Port == 0,
			"find_process": true, "default_domain_resolver": object{"server": directDNS, "strategy": strategy},
		},
		"experimental": object{"cache_file": object{"enabled": r.Port == 0, "path": "cache.db"}},
	}
	if outbound != nil {
		outbounds = append([]object{outbound}, outbounds...)
	} else {
		config["endpoints"] = []object{endpoint}
	}
	config["outbounds"] = outbounds
	if r.Mozilla {
		config["certificate"] = object{"store": "mozilla"}
	}
	return string(mustJSON(config)), nil
}

func (b *builder) ruleSets() []object {
	sets := make([]object, 0, len(b.sets))
	for _, name := range b.sets {
		address := adblockAddress
		if name != adblockSet {
			address = setAddress(name)
		}
		set := object{"type": "remote", "tag": name, "format": "binary", "url": address, "update_interval": "72h"}
		if b.emptySet != "" {
			set["initial_path"] = b.emptySet
		}
		sets = append(sets, set)
	}
	return sets
}
