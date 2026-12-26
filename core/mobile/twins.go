// FenOsa · 2026-12-26 · GPL-3.0

package mobile

import (
	"encoding/json"
	"fmt"
	"strings"
)

// Some providers have servers with a certificate that no authority has signed. Their links do not say how to tell it, but the whole
// configurations that the same address gives to Happ do. So a server from a link takes the place of its twin there.

const nameWithConfigs = "Happ/2.0"

// peer is what a server is recognised by: one address, asked for one name in one way, is one server.
type peer struct{ protocol, address, port, name, network string }

// tlsPeer tells which server it is when it is reached over ordinary TLS, and whether anything but the authorities is there to check it by.
func tlsPeer(server *Server) (at peer, checked, ok bool) {
	at = peer{protocol: server.Type, address: strings.ToLower(server.Address), port: fmt.Sprint(server.Port), network: "tcp"}
	var out map[string]any
	if server.Xray != nil {
		var list []map[string]any
		if json.Unmarshal(server.Xray, &list) != nil || len(list) == 0 {
			return at, false, false // a balancer has servers of its own
		}
		out = list[0]
		tls, _ := dig(out, "streamSettings", "tlsSettings").(map[string]any)
		if textOf(dig(out, "streamSettings", "security")) != "tls" {
			return at, false, false
		}
		at.name = strings.ToLower(textOf(tls["serverName"]))
		if network := textOf(dig(out, "streamSettings", "network")); network != "" && network != "raw" {
			at.network = network
		}
		insecure, _ := tls["allowInsecure"].(bool)
		return at, insecure || textOf(tls["pinnedPeerCertSha256"]) != "" || textOf(tls["verifyPeerCertByName"]) != "", true
	}
	if json.Unmarshal(server.Outbound, &out) != nil {
		return at, false, false
	}
	tls, _ := out["tls"].(map[string]any)
	if enabled, _ := tls["enabled"].(bool); !enabled || tls["reality"] != nil {
		return at, false, false
	}
	at.name = strings.ToLower(textOf(tls["server_name"]))
	if network := textOf(dig(out, "transport", "type")); network != "" {
		at.network = network
	}
	insecure, _ := tls["insecure"].(bool)
	return at, insecure, true
}

func lacksPins(servers []*Server) bool {
	for _, server := range servers {
		if _, checked, ok := tlsPeer(server); ok && !checked {
			return true
		}
	}
	return false
}

// completeByTwins leaves the name and the rules of a server as they are.
func completeByTwins(servers, twins []*Server) {
	known := make(map[peer]*Server)
	for _, twin := range twins {
		if at, checked, ok := tlsPeer(twin); ok && checked && twin.Xray != nil && known[at] == nil {
			known[at] = twin
		}
	}
	for _, server := range servers {
		at, checked, ok := tlsPeer(server)
		if twin := known[at]; ok && !checked && twin != nil {
			server.Outbound, server.Xray = nil, twin.Xray
		}
	}
}
