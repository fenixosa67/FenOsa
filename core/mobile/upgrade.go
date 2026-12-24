// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import "strings"

// upgradeOutbound turns settings that Xray no longer reads into those of today. Providers still send the old ones. The
// desktop program does the same in src/configs/common/XrayUpgrade.cpp.
func upgradeOutbound(outbound map[string]any) {
	settings, _ := outbound["settings"].(map[string]any)
	switch strings.ToLower(textOf(outbound["protocol"])) {
	case "vless", "vmess":
		flattenServers(settings, "vnext", true)
		if mux, _ := outbound["mux"].(map[string]any); settings != nil && settings["multiplex"] == nil && textOf(mux["enabled"]) == "true" {
			if multiplex := newMultiplex(mux); len(multiplex) > 0 {
				settings["multiplex"] = multiplex
			}
		}
		delete(outbound, "mux")
	case "trojan", "shadowsocks":
		flattenServers(settings, "servers", false)
	case "socks", "http":
		flattenServers(settings, "servers", true)
	}
	if through := textOf(dig(outbound["proxySettings"], "tag")); through != "" {
		inside(inside(outbound, "streamSettings"), "sockopt")["dialerProxy"] = through
	}
	delete(outbound, "proxySettings")
}

func inside(parent map[string]any, key string) map[string]any {
	child, ok := parent[key].(map[string]any)
	if !ok {
		child = map[string]any{}
		parent[key] = child
	}
	return child
}

// flattenServers: Xray had a list of servers, each with a list of users, and used the first of both. An address beside
// the list was stronger.
func flattenServers(settings map[string]any, list string, hasUsers bool) {
	servers, _ := settings[list].([]any)
	if _, found := settings[list]; !found {
		return
	}
	delete(settings, list)
	if textOf(settings["address"]) != "" || len(servers) == 0 {
		return
	}
	server, _ := servers[0].(map[string]any)
	moveUp := func(from map[string]any) {
		for key, value := range from {
			if !strings.EqualFold(key, "reverse") { // it would open this phone to the server
				settings[key] = value
			}
		}
	}
	if users, _ := server["users"].([]any); hasUsers && len(users) > 0 {
		user, _ := users[0].(map[string]any)
		moveUp(user)
	}
	moveUp(server)
	if hasUsers {
		delete(settings, "users")
	}
}

func newMultiplex(mux map[string]any) object {
	tcp := numberOf(mux["concurrency"])
	if tcp == 0 {
		tcp = 8
	}
	tcp = max(tcp, 0)
	udp := numberOf(mux["xudpConcurrency"])
	if mux["xudpConcurrency"] == nil && tcp > 0 {
		udp = 1
	}
	multiplex := object{}
	if tcp > 0 {
		multiplex["concurrency"] = tcp
	}
	if udp > 0 {
		multiplex["xudpConcurrency"] = udp
	}
	if quic := textOf(mux["xudpProxyUDP443"]); quic != "" && len(multiplex) > 0 {
		multiplex["xudpProxyUDP443"] = quic
	}
	return multiplex
}
