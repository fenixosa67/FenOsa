// FenOsa · 2026-12-26 · GPL-3.0

package mobile

import (
	"encoding/json"
	"fmt"
	"io"
	"net"
	"runtime/debug"
	"testing"
	"time"
)

type written struct {
	Inbounds []object
	Route    struct{ Rules []object }
}

func TestPerformanceInTheConfiguration(t *testing.T) {
	write := func(r request) (first object, rules []object) {
		t.Helper()
		r.Server = socksServer(1080)
		text, err := NewEngine(nil).ShowConfig(string(mustJSON(r)))
		var config written
		if err != nil || json.Unmarshal([]byte(text), &config) != nil {
			t.Fatal(err, text)
		}
		return config.Inbounds[0], config.Route.Rules
	}

	usual, rules := write(request{Idle: defaultIdle})
	if fmt.Sprint(usual["mtu"]) != "1500" || usual["udp_timeout"] != nil || rules[0]["action"] != "sniff" || rules[1]["protocol"] != "dns" {
		t.Errorf("the usual settings: %v, %v", usual, rules)
	}
	changed, rules := write(request{Idle: 60, MTU: 1380, NoSniff: true})
	if fmt.Sprint(changed["mtu"]) != "1380" || changed["udp_timeout"] != "1m0s" || rules[0]["action"] != "hijack-dns" || fmt.Sprint(rules[0]["port"]) != "53" {
		t.Errorf("other settings: %v, %v", changed, rules)
	}

	xray := readDocument(mustJSON(xrayServer(1080, "x"))).Servers[0]
	for idle, want := range map[time.Duration]string{0: "<nil>", time.Minute: "60"} {
		text, err := xrayConfig(xray, &bridge{port: 1}, idle)
		var config any
		if err != nil || json.Unmarshal([]byte(text), &config) != nil {
			t.Fatal(err)
		}
		if got := fmt.Sprint(dig(config, "policy", "levels", "0", "connIdle")); got != want {
			t.Errorf("Xray waits for %s s, not %s", got, want)
		}
	}
}

// echo gives back what it gets, so a connection stays open for as long as somebody lets it.
func echo(t *testing.T) int {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { listener.Close() })
	go func() {
		for {
			conn, err := listener.Accept()
			if err != nil {
				return
			}
			go func() { _, _ = io.Copy(conn, conn); conn.Close() }()
		}
	}()
	return listener.Addr().(*net.TCPAddr).Port
}

func TestLimitsOfTheUser(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	target := echo(t)
	// open starts the engine, opens connections one after the other and tells which of them still answer after a while.
	open := func(r request, count int, wait time.Duration) (alive []bool) {
		t.Helper()
		r.Server, r.Port = socksServer(1), freePort(t)
		r.Direct.Sites = []string{"ip_cidr:127.0.0.0/8"}
		engine := NewEngine(nil)
		if err := engine.Start(string(mustJSON(r))); err != nil {
			t.Fatal(err)
		}
		defer engine.Stop()
		connections := make([]net.Conn, count)
		says := func(conn net.Conn) bool {
			_ = conn.SetDeadline(time.Now().Add(2 * time.Second))
			_, _ = conn.Write([]byte{1})
			_, err := io.ReadFull(conn, make([]byte, 1))
			return err == nil
		}
		for i := range connections {
			conn, err := net.Dial("tcp", fmt.Sprintf("127.0.0.1:%d", r.Port))
			if err != nil {
				t.Fatal(err)
			}
			defer conn.Close()
			connections[i] = conn
			_, _ = conn.Write([]byte{5, 1, 0})
			_, _ = io.ReadFull(conn, make([]byte, 2))
			_, _ = conn.Write([]byte{5, 1, 0, 1, 127, 0, 0, 1, byte(target >> 8), byte(target)})
			_, _ = io.ReadFull(conn, make([]byte, 10))
			if !says(conn) {
				t.Fatalf("connection %d does not open", i)
			}
			time.Sleep(20 * time.Millisecond)
		}
		time.Sleep(wait)
		for _, conn := range connections {
			alive = append(alive, says(conn))
		}
		return alive
	}
	for _, c := range []struct {
		name string
		r    request
		want []bool
	}{
		{"no limits", request{}, []bool{true, true, true, true}},
		{"two at once", request{TCP: 2}, []bool{false, false, true, true}},
		{"silent for a second", request{Idle: 1}, []bool{false, false, false, false}},
	} {
		t.Run(c.name, func(t *testing.T) {
			if got := open(c.r, 4, 3*time.Second); fmt.Sprint(got) != fmt.Sprint(c.want) {
				t.Errorf("still open: %v, not %v", got, c.want)
			}
		})
	}
}

func TestMemoryLimitOfTheUser(t *testing.T) {
	if err := Setup(t.TempDir()); err != nil {
		t.Fatal(err)
	}
	before := debug.SetMemoryLimit(-1)
	defer debug.SetMemoryLimit(before)
	for mib, want := range map[int]int64{128: 128 << 20, 0: 1<<63 - 1} {
		engine := NewEngine(nil)
		if err := engine.Start(string(mustJSON(request{Server: socksServer(1), Port: freePort(t), Memory: mib}))); err != nil {
			t.Fatal(err)
		}
		engine.Stop()
		if got := debug.SetMemoryLimit(-1); got != want {
			t.Errorf("%d MiB: the limit is %d, not %d", mib, got, want)
		}
	}
}
