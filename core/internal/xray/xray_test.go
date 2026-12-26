// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"testing"
	"time"

	_ "github.com/xtls/xray-core/app/dispatcher"
	_ "github.com/xtls/xray-core/app/log"
	_ "github.com/xtls/xray-core/app/proxyman/inbound"
	_ "github.com/xtls/xray-core/app/proxyman/outbound"
	"github.com/xtls/xray-core/core"
	_ "github.com/xtls/xray-core/proxy/dokodemo"
	_ "github.com/xtls/xray-core/proxy/freedom"
	_ "github.com/xtls/xray-core/transport/internet/tcp"
)

// answerer sends everything back in capitals.
func answerer(t *testing.T) int {
	t.Helper()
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
			go func() {
				defer conn.Close()
				buffer := make([]byte, 100)
				for n, err := conn.Read(buffer); err == nil; n, err = conn.Read(buffer) {
					_, _ = conn.Write(bytes.ToUpper(buffer[:n]))
				}
			}()
		}
	}()
	return listener.Addr().(*net.TCPAddr).Port
}

func freePort(t *testing.T) int {
	t.Helper()
	opened, free, err := reserve([]address{{defaultListenHost, 0}})
	if err != nil {
		t.Fatal(err)
	}
	opened.close()
	return free[0].port
}

// forwarding listens on every port and passes all on to target.
func forwarding(target int, ports ...int) string {
	var inbounds []string
	for _, port := range ports {
		inbounds = append(inbounds, fmt.Sprintf(`{"listen":"127.0.0.1","port":%d,"protocol":"dokodemo-door","settings":{"address":"127.0.0.1","port":%d,"network":"tcp"}}`, port, target))
	}
	return fmt.Sprintf(`{"log":{"loglevel":"none"},"inbounds":[%s],"outbounds":[{"protocol":"freedom","settings":{"firewall":[{"action":"allow"}]}}]}`, strings.Join(inbounds, ","))
}

func connect(t *testing.T, port int) net.Conn {
	t.Helper()
	conn, err := net.Dial("tcp", address{defaultListenHost, port}.String())
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { conn.Close() })
	_ = conn.SetDeadline(time.Now().Add(20 * time.Second))
	return conn
}

func ask(t *testing.T, port int) string {
	t.Helper()
	conn := connect(t, port)
	defer conn.Close()
	_, _ = conn.Write([]byte("hello"))
	answer := make([]byte, 5)
	if _, err := io.ReadFull(conn, answer); err != nil {
		return "error"
	}
	return string(answer)
}

func eventually(t *testing.T, what string, done func() bool) {
	t.Helper()
	for end := time.Now().Add(20 * time.Second); !done(); time.Sleep(5 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal("no ", what)
		}
	}
}

func catchFailures(t *testing.T) func() []string {
	t.Helper()
	var mu sync.Mutex
	var failures []string
	before := FailureLog
	FailureLog = func(message string) {
		mu.Lock()
		defer mu.Unlock()
		failures = append(failures, message)
	}
	t.Cleanup(func() { FailureLog = before })
	return func() []string {
		mu.Lock()
		defer mu.Unlock()
		return slices.Clone(failures)
	}
}

func TestLayout(t *testing.T) {
	l, err := parseLayout(`{"outbounds":[ {"b":1.0, "a":12345678901234567890} ],"inbounds":[{"port":1,"tag":"x"},{"port":2,"listen":"::1"}]}`)
	if err != nil {
		t.Fatal(err)
	}
	if !slices.Equal(l.addresses, []address{{"127.0.0.1", 1}, {"::1", 2}}) {
		t.Error(l.addresses)
	}
	const moved = `{"inbounds":[{"port":7,"tag":"x"},{"listen":"::1","port":8}],"outbounds":[{"b":1.0,"a":12345678901234567890}]}`
	if got, err := l.render([]address{{port: 7}, {port: 8}}); err != nil || got != moved {
		t.Error(got, err)
	}
	const original = `{"inbounds":[{"port":1,"tag":"x"},{"listen":"::1","port":2}],"outbounds":[{"b":1.0,"a":12345678901234567890}]}`
	if got, err := l.render(l.addresses); err != nil || got != original {
		t.Error("the first render changed the layout: ", got, err)
	}

	for config, want := range map[string]string{
		`{`:                                   "xray gate: parse config: ",
		`{"inbounds":{}}`:                     "xray gate: parse inbounds: ",
		`{}`:                                  "xray gate: config has no inbounds to gate",
		`{"inbounds":[]}`:                     "xray gate: config has no inbounds to gate",
		`{"inbounds":[1]}`:                    "xray gate: parse inbounds: ",
		`{"inbounds":[{"port":"1000-2000"}]}`: "xray gate: inbound without a fixed port cannot be gated",
		`{"inbounds":[{"port":5},{"listen":"::1"}]}`: "xray gate: inbound without a fixed port cannot be gated",
	} {
		if _, err := parseLayout(config); err == nil || !strings.HasPrefix(err.Error(), want) {
			t.Errorf("%s: %v", config, err)
		}
	}
}

func TestGate(t *testing.T) {
	first, second := freePort(t), freePort(t)
	gate, err := newGate(forwarding(answerer(t), first, second), time.Millisecond, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer gate.Close()
	if gate.Instance() != nil {
		t.Error("started before anybody came")
	}
	for _, port := range []int{first, second} {
		if got := ask(t, port); got != "HELLO" {
			t.Errorf("port %d: %q", port, got)
		}
	}
	instance := gate.Instance()

	// A connection keeps the instance and ends with it.
	open := connect(t, first)
	_, _ = open.Write([]byte("x"))
	eventually(t, "connection", func() bool { gate.usage.mu.Lock(); defer gate.usage.mu.Unlock(); return gate.usage.active == 1 })
	if time.Sleep(5 * time.Millisecond); gate.takeUnused() != nil {
		t.Error("the sweeper took an instance in use")
	}
	eventually(t, "way to the instance", func() bool {
		run := gate.run
		run.carried.mu.Lock()
		defer run.carried.mu.Unlock()
		return len(run.carried.open) == 2
	})
	gate.Recycle()
	if _, err := io.ReadAll(open); errors.Is(err, os.ErrDeadlineExceeded) {
		t.Error("a connection outlived its instance")
	}
	if gate.Instance() != nil {
		t.Error("a retired instance is still there")
	}
	if got := ask(t, second); got != "HELLO" || gate.Instance() == instance {
		t.Errorf("after a recycle: %q", got)
	}

	eventually(t, "rest", func() bool {
		unused := gate.takeUnused()
		if unused != nil {
			unused.close()
		}
		return unused != nil
	})
	if gate.Instance() != nil || ask(t, first) != "HELLO" {
		t.Error("an idle instance must end and come back")
	}

	open = connect(t, first)
	gate.Close()
	if _, err := io.ReadAll(open); errors.Is(err, os.ErrDeadlineExceeded) {
		t.Error("a connection outlived the gate")
	}
	if _, err := gate.current(); !errors.Is(err, errGateClosed) {
		t.Error(err)
	}
	gate.Close()
	gate.Recycle()
}

func TestGateFailures(t *testing.T) {
	tests := []struct {
		name   string
		err    error
		starts int32
	}{
		{"for good", errors.New("no way"), 1},
		{"port taken", &net.OpError{Op: "listen", Err: os.NewSyscallError("bind", syscall.EADDRINUSE)}, startAttempts},
		{"port taken on Windows", fmt.Errorf("start: %w", wsaAddressInUse), startAttempts},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			failures := catchFailures(t)
			var starts atomic.Int32
			port, other := freePort(t), freePort(t)
			gate, err := newGate(forwarding(1, port, other), 0, func(*core.Instance) error {
				starts.Add(1)
				return test.err
			})
			if err != nil {
				t.Fatal(err)
			}
			defer gate.Close()
			var all sync.WaitGroup
			for range 5 { // together: they share one failure
				all.Go(func() {
					if _, err := gate.current(); !errors.Is(err, test.err) {
						t.Error(err)
					}
				})
			}
			all.Wait()
			want := fmt.Sprintf("Xray gate: cannot start the instance behind 127.0.0.1:%d and 1 more ports, dropping its connections: %v", port, test.err)
			if got := failures(); starts.Load() != test.starts || len(got) != 1 || got[0] != want {
				t.Errorf("%d starts, %q", starts.Load(), got)
			}
			if got := ask(t, port); got != "error" {
				t.Errorf("%q", got)
			}
		})
	}
}

func TestSweepInterval(t *testing.T) {
	for idle, want := range map[time.Duration]time.Duration{
		0: maxSweepInterval, time.Second: minSweepInterval, 10 * time.Second: 5 * time.Second, time.Hour: maxSweepInterval,
	} {
		if got := sweepInterval(idle); got != want {
			t.Errorf("%v: %v, want %v", idle, got, want)
		}
	}
}

func TestStack(t *testing.T) {
	server := answerer(t)
	for _, lazy := range []bool{false, true} {
		t.Run(fmt.Sprint("lazy ", lazy), func(t *testing.T) {
			port, full := freePort(t), []int{freePort(t), freePort(t), freePort(t)}
			options := StackOptions{NeedXray: true, Config: forwarding(server, port), Lazy: lazy}
			for _, port := range full {
				options.FullConfigs = append(options.FullConfigs, forwarding(server, port))
			}
			stack := new(Stack)
			defer stack.Close()
			if err := stack.Start(options); err != nil {
				t.Fatal(err)
			}
			live := 1
			if lazy {
				live = 0
			}
			if got := len(stack.Instances()); got != live {
				t.Errorf("%d instances at the start", got)
			}
			if a, b := ask(t, port), ask(t, full[2]); a != "HELLO" || b != "HELLO" {
				t.Errorf("%q %q", a, b)
			}
			before := stack.Instances()
			if len(before) != 2 {
				t.Fatalf("%d instances after two connections", len(before))
			}
			stack.Recycle(0)
			after := stack.Instances()
			if len(after) != live || slices.Contains(after, before[0]) {
				t.Errorf("%d instances after a recycle", len(after))
			}
			stack.Recycle(time.Hour)
			if again := stack.Instances(); !slices.Equal(again, after) {
				t.Error("recycled twice within the cooldown")
			}
			if got := ask(t, port); got != "HELLO" {
				t.Errorf("after a recycle: %q", got)
			}
			stack.Close()
			stack.Close()
			stack.Recycle(0)
			if stack.Instances() != nil {
				t.Error("a closed stack has instances")
			}
		})
	}
}

// A stack that cannot start gives back everything it took.
func TestStackFailure(t *testing.T) {
	port, first, last := freePort(t), freePort(t), freePort(t)
	stack := new(Stack)
	err := stack.Start(StackOptions{NeedXray: true, Config: forwarding(1, port), FullConfigs: []string{forwarding(1, first), `{}`, forwarding(1, last), `{`}})
	if err == nil || err.Error() != "xray gate: config has no inbounds to gate" {
		t.Error(err)
	}
	opened, err := listenOn([]address{{"127.0.0.1", port}, {"127.0.0.1", first}, {"127.0.0.1", last}})
	if err != nil {
		t.Error(err)
	}
	opened.close()
}

func TestClosedWhileStarting(t *testing.T) {
	port := freePort(t)
	stack := new(Stack)
	err := stack.Start(StackOptions{NeedXray: true, Config: forwarding(1, port), Egress: func() (string, uint32) {
		stack.Close()
		return "", 0
	}})
	if err != nil || stack.Instances() != nil {
		t.Error(err)
	}
	opened, err := listenOn([]address{{"127.0.0.1", port}})
	if err != nil {
		t.Error("the instance still runs: ", err)
	}
	opened.close()
}

func TestNilStack(t *testing.T) {
	var stack *Stack
	stack.Recycle(0)
	stack.Close()
	if stack.Instances() != nil {
		t.Error("instances out of nothing")
	}
}

// A restart that failed must not be the end of the resident instance.
func TestResidentComesBack(t *testing.T) {
	failures := catchFailures(t)
	port, server := freePort(t), answerer(t)
	stack := new(Stack)
	defer stack.Close()
	if err := stack.Start(StackOptions{NeedXray: true, Config: forwarding(server, port)}); err != nil {
		t.Fatal(err)
	}
	works := stack.resident.config
	stack.resident.config = forwarding(server, port, port) // cannot listen twice, at least where ports are not shared
	stack.Recycle(0)
	if listenersSharePorts {
		t.Skip("the start does not fail here")
	}
	if got := failures(); len(got) != 1 || !strings.HasPrefix(got[0], "Xray: cannot restart the instance for a network reset: ") {
		t.Errorf("%q", got)
	}
	stack.resident.config = works
	stack.Recycle(0)
	if got := ask(t, port); got != "HELLO" {
		t.Errorf("%q", got)
	}
}

func TestProbes(t *testing.T) {
	server, first, second := answerer(t), freePort(t), freePort(t)
	prepared := 0
	probes, errs := StartProbes([]string{forwarding(server, first), `{"inbounds":3}`, forwarding(server, second)}, func(*core.Instance) error {
		if prepared++; prepared == 2 {
			return errors.New("not this one")
		}
		return nil
	}, false)
	instances := probes.instances
	if len(instances) != 3 || instances[0] == nil || instances[1] != nil || instances[2] != nil {
		t.Fatal(instances)
	}
	if len(errs) != 3 || errs[0] != nil || errs[1] == nil || errs[2] == nil || errs[2].Error() != "not this one" {
		t.Fatal(errs)
	}
	if got := ask(t, first); got != "HELLO" {
		t.Errorf("%q", got)
	}
	ended := false
	life := instances[0].GetFeature((*lifetime)(nil)).(*lifetime)
	end := life.end
	life.end = func() { ended = true; end() }
	if probes.Close(); !ended {
		t.Error("the probe's context outlives it")
	}
}

// The end of one direction reaches the other side and leaves the other direction open.
func TestRelayHalfClose(t *testing.T) {
	pair := func() (near, far *net.TCPConn) {
		listener, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil {
			t.Fatal(err)
		}
		defer listener.Close()
		dialed := connect(t, listener.Addr().(*net.TCPAddr).Port)
		accepted, err := listener.Accept()
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { accepted.Close() })
		return accepted.(*net.TCPConn), dialed.(*net.TCPConn)
	}
	a, client := pair()
	b, server := pair()
	ended := make(chan struct{})
	go func() { relay(a, b); close(ended) }()

	_, _ = client.Write([]byte("question"))
	_ = client.CloseWrite()
	if got, err := io.ReadAll(server); string(got) != "question" || err != nil {
		t.Errorf("%q %v", got, err)
	}
	_, _ = server.Write([]byte("answer"))
	_ = server.CloseWrite()
	if got, err := io.ReadAll(client); string(got) != "answer" || err != nil {
		t.Errorf("%q %v", got, err)
	}
	<-ended
}

func TestConnections(t *testing.T) {
	var c connections
	a, _ := net.Pipe()
	b, _ := net.Pipe()
	if !c.add(a) || !c.add(b) {
		t.Fatal("refused")
	}
	c.remove(b)
	c.close()
	if _, err := a.Write([]byte("x")); !errors.Is(err, io.ErrClosedPipe) {
		t.Error("still open: ", err)
	}
	if err := b.SetDeadline(time.Now()); err != nil {
		t.Error("a removed connection was closed: ", err)
	}
	if c.add(b) {
		t.Error("added after the end")
	}
	c.close()
}
