// FenOsa · 2026-12-26 · GPL-3.0

package mobile

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestTwinsBringPins(t *testing.T) {
	const (
		user = "11111111-2222-3333-4444-555555555555"
		pin  = "0f1e2d3c4b5a69788796a5b4c3d2e1f00f1e2d3c4b5a69788796a5b4c3d2e1f0"
	)
	links := strings.Join([]string{
		"vless://" + user + "@own.example:443?type=ws&path=%2Fa&security=tls&sni=name.example#Own certificate",
		"vless://" + user + "@own.example:443?type=xhttp&path=%2Fa&security=tls&sni=name.example#Another way in",
		"vless://" + user + "@plain.example:443?type=tcp&security=tls&sni=plain.example#Authority",
		"vless://" + user + "@own.example:443?type=tcp&security=reality&pbk=Z84J2IelR9ch3k8VtlVhhs5ycBUlXA7wHBWcBrjqnAw&sni=name.example#Reality",
	}, "\n")
	config := func(host, network, pin string) object {
		tls := object{"serverName": strings.Replace(host, "own.", "name.", 1)}
		if pin != "" {
			tls["pinnedPeerCertSha256"] = pin
		}
		return object{"remarks": "whole " + host, "outbounds": []object{{"tag": "proxy", "protocol": "vless",
			"settings":       object{"vnext": []object{{"address": host, "port": 443, "users": []object{{"id": user, "encryption": "none"}}}}},
			"streamSettings": object{"network": network, "security": "tls", "tlsSettings": tls}}}}
	}
	configs := mustJSON([]object{config("own.example", "ws", pin), config("plain.example", "tcp", "")})

	var asked []string
	provider := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		asked = append(asked, r.UserAgent()+" "+r.Header.Get("x-hwid"))
		if strings.HasPrefix(r.UserAgent(), "Happ/") {
			_, _ = w.Write(configs)
			return
		}
		_, _ = w.Write([]byte(links))
	}))
	defer provider.Close()

	got := answer{document: &document{}}
	text := NewEngine(nil).FetchSubscription(provider.URL, `{"User-Agent":"FenOsa/1.3.0","x-hwid":"abc"}`, false)
	if err := json.Unmarshal([]byte(text), &got); err != nil {
		t.Fatal(err)
	}
	if want := []string{"FenOsa/1.3.0 abc", "Happ/2.0 abc"}; strings.Join(asked, ",") != strings.Join(want, ",") {
		t.Errorf("asked as %q instead of %q", asked, want)
	}
	if len(got.Servers) != 4 {
		t.Fatalf("%d servers instead of 4: %s", len(got.Servers), text)
	}
	for i, want := range []struct {
		name     string
		isPinned bool
	}{{"Own certificate", true}, {"Another way in", false}, {"Authority", false}, {"Reality", false}} {
		server := got.Servers[i]
		if pinned := strings.Contains(string(server.Xray), pin); server.Name != want.name || pinned != want.isPinned {
			t.Errorf("%q: pinned %v instead of %q: %v", server.Name, pinned, want.name, want.isPinned)
		}
		if (server.Outbound != nil) == (server.Xray != nil) {
			t.Errorf("%q has to have one way out: %s", server.Name, mustJSON(server))
		}
	}

	asked, links = nil, strings.SplitAfter(links, "\n")[3]
	NewEngine(nil).FetchSubscription(provider.URL, `{"User-Agent":"FenOsa/1.3.0"}`, false)
	if len(asked) != 1 {
		t.Errorf("asked %d times though no server needs it", len(asked))
	}
}
