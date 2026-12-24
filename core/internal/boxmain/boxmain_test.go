// FenOsa · 2026-12-23 · GPL-3.0

package boxmain

import (
	"context"
	"fmt"
	"net"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/sagernet/sing-box/option"
)

const harmless = `{"log":{"disabled":true},"inbounds":[{"type":"mixed","tag":"in","listen":"127.0.0.1"}],` +
	`"outbounds":[{"type":"direct","tag":"out"}]}`

func TestCreateAndClose(t *testing.T) {
	var events []string
	created, cancel, err := Create([]byte(harmless), func(ctx context.Context) {
		if ctx == nil {
			t.Error("no context")
		}
		events = append(events, "created")
	}, func(options *option.Options) {
		events = append(events, fmt.Sprintf("adjust %d", len(options.Inbounds)))
	})
	if err != nil {
		t.Fatal(err)
	}
	if got := strings.Join(events, ", "); got != "adjust 1, created" {
		t.Errorf("events: %s", got)
	}
	if created.Context().Err() != nil {
		t.Error("the context is over already")
	}
	if _, found := created.Outbound().Outbound("out"); !found {
		t.Error("the outbound is missing")
	}
	var said []string
	created.CloseWithTimeout(cancel, 10*time.Second, func(words ...any) { said = append(said, fmt.Sprintln(words...)) }, true)
	if len(said) != 1 || !strings.HasPrefix(said[0], "[Info] sing-box closed in ") || !strings.HasSuffix(said[0], " ms\n") {
		t.Errorf("said %q", said)
	}
	if created.Context().Err() == nil {
		t.Error("the context goes on")
	}
}

func TestSlowClose(t *testing.T) {
	for _, wait := range []bool{true, false} {
		created, cancel, err := Create([]byte(harmless), nil)
		if err != nil {
			t.Fatal(err)
		}
		said := make(chan string, 4)
		slow := func() { time.Sleep(200 * time.Millisecond); cancel() }
		created.CloseWithTimeout(slow, 10*time.Millisecond, func(words ...any) { said <- fmt.Sprint(words[0]) }, wait)
		if first := <-said; first != "[Warning] sing-box close takes longer than expected" {
			t.Errorf("said %q first", first)
		}
		if waited := len(said) == 1; waited != wait {
			t.Errorf("wait %t, but %d more lines", wait, len(said))
		}
		if second := <-said; second != "[Info] sing-box closed in" {
			t.Errorf("said %q then", second)
		}
	}
}

func TestErrors(t *testing.T) {
	taken, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer taken.Close()
	port := taken.Addr().(*net.TCPAddr).Port
	tests := []struct {
		content string
		create  string // how the error begins
		check   string
	}{
		{`{`, "decode config at {: ", "decode config at {: "},
		{`{"inbounds":[{"type":"mixed","listen":"127.0.0.1","tls":{"enabled":true}}]}`,
			"create service: initialize inbound[0]: ", "initialize inbound[0]: "},
		// Whether a port is free shows only at the start.
		{fmt.Sprintf(`{"inbounds":[{"type":"mixed","listen":"127.0.0.1","listen_port":%d}]}`, port), "start service: ", ""},
	}
	for _, test := range tests {
		_, _, err := Create([]byte(test.content), nil)
		if err == nil || !strings.HasPrefix(err.Error(), test.create) {
			t.Errorf("Create(%s): %v", test.content, err)
		}
		err = Check([]byte(test.content))
		if (err == nil) != (test.check == "") || err != nil && !strings.HasPrefix(err.Error(), test.check) {
			t.Errorf("Check(%s): %v", test.content, err)
		}
	}
	if err := Check([]byte(harmless)); err != nil {
		t.Error(err)
	}
}

func TestReadOptionsTakesControlAway(t *testing.T) {
	const content = `{"endpoints":[{"type":"tailscale","tag":"a","state_directory":"tailscale/7","taildrop_directory":"/etc"},` +
		`{"type":"tailscale","tag":"b","state_directory":"/etc"}],"experimental":{"debug":{"listen":"127.0.0.1:1"}}}`
	options, err := readOptions(withRegistries(context.Background()), []byte(content))
	if err != nil {
		t.Fatal(err)
	}
	if options.Experimental.Debug != nil {
		t.Error("the debug options are still there")
	}
	for i, want := range []string{"tailscale/7", "tailscale"} {
		tailscale := options.Endpoints[i].Options.(*option.TailscaleEndpointOptions)
		if tailscale.StateDirectory != want || tailscale.TaildropDirectory != "Taildrop" {
			t.Errorf("got %q and %q", tailscale.StateDirectory, tailscale.TaildropDirectory)
		}
	}
}

func TestIsProfileFolder(t *testing.T) {
	tests := map[string]bool{
		"tailscale/0": true, "tailscale/12": true, "tailscale/2147483647": true,
		"": false, "tailscale": false, "tailscale/": false, "tailscale/012": false, "tailscale/+1": false,
		"tailscale/2147483648": false, "tailscale/1/..": false, "tailscale/../1": false, `tailscale\1`: false,
		"/tailscale/1": false, "tailscale/-1": false, "tailscale/1 ": false,
	}
	for folder, want := range tests {
		if got := isProfileFolder(folder); got != want {
			t.Errorf("isProfileFolder(%q) = %t", folder, got)
		}
	}
}

func TestFileOwner(t *testing.T) {
	lookup := func(name string) (int, int) {
		if name == "anna" {
			return 501, 20
		}
		return 0, 0
	}
	tests := []struct {
		uid, gid, user   string
		wantUID, wantGID int
	}{
		{"1000", "1001", "x", 1000, 1001},
		{"", "", "anna", 501, 20},
		{"0", "0", "anna", 501, 20},
		{"0", "0", "root", os.Getuid(), os.Getgid()},
		{"1000", "0", "anna", os.Getuid(), os.Getgid()},
		{"", "", "", os.Getuid(), os.Getgid()},
	}
	for _, test := range tests {
		environment := map[string]string{"SUDO_UID": test.uid, "SUDO_GID": test.gid, "SUDO_USER": test.user}
		uid, gid := fileOwner(func(name string) string { return environment[name] }, lookup)
		if uid != test.wantUID || gid != test.wantGID {
			t.Errorf("%+v: got %d:%d", test, uid, gid)
		}
	}
}
