// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"FenOsaCore/gen"
)

// freePort asks the system for a port of the loopback address that nobody uses.
func freePort(t *testing.T) int {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	return listener.Addr().(*net.TCPAddr).Port
}

// localConfig is a box that only listens on, and connects to, this computer.
func localConfig(port int) *string {
	return new(fmt.Sprintf(`{
		"log": {"disabled": true},
		"inbounds": [{"type": "mixed", "tag": "in", "listen": "127.0.0.1", "listen_port": %d}],
		"outbounds": [{"type": "direct", "tag": "direct"}, {"type": "block", "tag": "block"}],
		"experimental": {"clash_api": {}},
		"route": {"rules": [{"ip_cidr": ["127.0.0.0/8"], "outbound": "direct"}], "final": "block"}
	}`, port))
}

func TestStartAndStop(t *testing.T) {
	c := newCore(false)
	t.Cleanup(func() { _, _ = c.Stop(nil, nil) })
	port := freePort(t)
	request := &gen.LoadConfigReq{CoreConfig: localConfig(port)}
	if answer, _ := c.Start(nil, request); answer.Error != nil {
		t.Fatal(answer.GetError())
	}
	if answer, _ := c.Start(nil, request); answer.GetError() != "instance already started" {
		t.Errorf("a second start: %v", answer)
	}

	site := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, "hello") }))
	defer site.Close()
	client := &http.Client{Timeout: 5 * time.Second, Transport: &http.Transport{
		Proxy: http.ProxyURL(&url.URL{Scheme: "socks5", Host: fmt.Sprintf("127.0.0.1:%d", port)}),
	}}
	answer, err := client.Get(site.URL)
	if err != nil {
		t.Fatal(err)
	}
	content, _ := io.ReadAll(answer.Body)
	_ = answer.Body.Close()
	if string(content) != "hello" {
		t.Errorf("read %q through the box", content)
	}

	seen, err := c.QueryConnections(nil, &gen.QueryConnectionsReq{})
	if err != nil || len(seen.Active) != 1 {
		t.Fatalf("connections: %v, %v", seen, err)
	}
	open := seen.Active[0]
	if open.GetOutbound() != "direct" || open.GetNetwork() != "tcp" || open.GetRuleItem() != "ip_cidr=127.0.0.0/8" || open.GetDownload() == 0 {
		t.Errorf("the connection: %v", open)
	}
	if stats, err := c.QueryStats(nil, nil); err != nil || stats.Downs["direct"] == 0 || len(stats.Ups) != 2 {
		t.Errorf("stats: %v, %v", stats, err)
	}
	closed, err := c.CloseConnections(nil, &gen.CloseConnectionsRequest{Ids: []string{"nonsense", open.GetId()}})
	if err != nil || closed.GetClosed() != 1 {
		t.Errorf("closing: %v, %v", closed, err)
	}
	waitFor(t, func() bool {
		after, _ := c.QueryConnections(nil, &gen.QueryConnectionsReq{ClosedAfter: seen.ClosedSeq})
		return len(after.Active) == 0 && len(after.Closed) == 1 && after.Closed[0].GetId() == open.GetId() &&
			after.Closed[0].GetRuleItem() == open.GetRuleItem() && after.GetClosedSeq() > seen.GetClosedSeq()
	})

	if answer, _ := c.Stop(nil, nil); answer.Error != nil {
		t.Error(answer.GetError())
	}
	if c.box.Load() != nil || c.xray.Load() != nil {
		t.Error("something is left after the stop")
	}
	if answer, _ := c.Start(nil, request); answer.Error != nil {
		t.Errorf("the port is not free again: %s", answer.GetError())
	}
}

func waitFor(t *testing.T, done func() bool) {
	t.Helper()
	for end := time.Now().Add(5 * time.Second); !done(); time.Sleep(20 * time.Millisecond) {
		if time.Now().After(end) {
			t.Error("did not happen within 5 seconds")
			return
		}
	}
}

func TestStartThatFailsLeavesNothing(t *testing.T) {
	taken, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer taken.Close()
	c := newCore(false)
	tests := map[string]*gen.LoadConfigReq{
		"a broken one":         {CoreConfig: new("{")},
		"a port that is taken": {CoreConfig: localConfig(taken.Addr().(*net.TCPAddr).Port)},
		"a broken Xray": {
			CoreConfig: localConfig(freePort(t)),
			NeedXray:   new(true),
			XrayConfig: new("{"),
		},
		"no such program": {
			CoreConfig:       localConfig(freePort(t)),
			NeedExtraProcess: new(true),
			ExtraProcessPath: new(filepath.Join(t.TempDir(), "none.exe")),
		},
	}
	for name, request := range tests {
		if answer, _ := c.Start(nil, request); answer.GetError() == "" {
			t.Errorf("%s: started", name)
		}
		if c.box.Load() != nil || c.xray.Load() != nil || c.extra != nil || c.stopWatching != nil {
			t.Errorf("%s: something is left", name)
		}
	}
}

func TestExtraCommand(t *testing.T) {
	command, err := extraCommand(&gen.LoadConfigReq{
		ExtraProcessPath: new("tool"),
		ExtraProcessArgs: new(`run -c "%s" --rate 50% '%s'`),
		ExtraProcessConf: new("secret"),
		ExtraNoOut:       new(true),
	})
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(command.Scratch)
	content, err := os.ReadFile(command.Args[2])
	if err != nil || string(content) != "secret" {
		t.Errorf("configuration file: %q, %v", content, err)
	}
	if want := []string{"run", "-c", command.Args[2], "--rate", "50%", "%s"}; !slices.Equal(command.Args, want) {
		t.Errorf("arguments %q, want %q", command.Args, want)
	}
	if command.Path != "tool" || !command.Quiet || command.Scratch == "" {
		t.Errorf("command %+v", command)
	}

	command, err = extraCommand(&gen.LoadConfigReq{ExtraProcessArgs: new("-c %s")})
	if err != nil || command.Scratch != "" || !slices.Equal(command.Args, []string{"-c", "%s"}) {
		t.Errorf("without a configuration: %+v, %v", command, err)
	}
	if _, err = extraCommand(&gen.LoadConfigReq{ExtraProcessArgs: new(`"open`)}); err == nil || !strings.HasPrefix(err.Error(), "Failed to parse args") {
		t.Errorf("an open quote: %v", err)
	}
}

func TestCheckConfig(t *testing.T) {
	c := newCore(false)
	if answer, _ := c.CheckConfig(nil, &gen.LoadConfigReq{CoreConfig: localConfig(1)}); answer.Error != nil {
		t.Errorf("a good one: %s", answer.GetError())
	}
	if answer, _ := c.CheckConfig(nil, &gen.LoadConfigReq{CoreConfig: new(`{"outbounds":[{"type":"none"}]}`)}); answer.GetError() == "" {
		t.Error("an unknown outbound was accepted")
	}
	if answer, _ := c.CheckConfig(nil, &gen.LoadConfigReq{NeedXray: new(true), XrayConfig: new("{")}); answer.GetError() == "" {
		t.Error("a broken Xray configuration was accepted")
	}
}
