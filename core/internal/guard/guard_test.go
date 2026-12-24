// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"syscall"
	"testing"
	"testing/synctest"
	"time"
)

func TestReadSettings(t *testing.T) {
	folder := t.TempDir()
	program := filepath.Join(folder, "a program.exe")
	quoted := func(path string) string { return strings.ReplaceAll(path, `\`, `\\`) }
	got, err := readSettings(`{"allow_lan":true,"tun_name":"fenosa-tun","tun_cidrs":["172.19.0.1/30"," fdfe:dcba:9876::1/126 ",""],` +
		`"extra_paths":["` + quoted(program) + `","relative","",".","` + quoted(folder) + `/x/../a program.exe"],` +
		`"bridge_name":"fenosa-br","api_port":9090,"keep_states":true}` + "\n")
	if err != nil {
		t.Fatal(err)
	}
	want := settings{true, "fenosa-tun", prefixes("172.19.0.1/30", "fdfe:dcba:9876::1/126"), []string{program}, "fenosa-br", 9090, true}
	if fmt.Sprint(*got) != fmt.Sprint(want) {
		t.Errorf("got  %v\nwant %v", *got, want)
	}
}

func TestReadSettingsRefuses(t *testing.T) {
	tests := []struct{ line, want string }{
		{"", "invalid configuration: "},
		{"[]", "invalid configuration: "},
		{`{"api_port":70000}`, "invalid configuration: "},
		{`{"tun_name":"a\" all"}`, `invalid tun name "a\" all"`},
		{`{"tun_name":"1234567890123456"}`, `invalid tun name "1234567890123456"`},
		{`{"tun_name":"a\nb"}`, `invalid tun name "a\nb"`},
		{`{"tun_name":"a\n"}`, `invalid tun name "a\n"`},
		{`{"bridge_name":"1234567890123"}`, `invalid bridge name "1234567890123"`},
		{`{"tun_cidrs":["172.19.0.1"]}`, `invalid tun address "172.19.0.1"`},
	}
	for _, test := range tests {
		_, err := readSettings(test.line)
		if err == nil || !strings.HasPrefix(err.Error(), test.want) || codeOf(err) != codeConfig {
			t.Errorf("%s: %v", test.line, err)
		}
	}
}

func TestPermitExecutable(t *testing.T) {
	defer func() { permitted = nil }()
	first := filepath.Join(t.TempDir(), "FenOsaCore.exe")
	PermitExecutable(first)
	PermitExecutable(first + string(filepath.Separator))
	PermitExecutable(filepath.Join(filepath.Dir(first), "other.exe"))
	if len(permitted) != 2 || permitted[0] != first {
		t.Errorf("permitted: %q", permitted)
	}
}

func TestLANResolvers(t *testing.T) {
	got := lanResolvers("# a comment\nnameserver 192.168.1.1\nnameserver 1.1.1.1\n  nameserver\tfe80::1%eth0 more\n" +
		"nameserver ::ffff:10.0.0.1\nnameserver\nnameserver nonsense\nsearch 10.0.0.2\nnameserver 127.0.0.53")
	if fmt.Sprint(got) != "[192.168.1.1 fe80::1 10.0.0.1]" {
		t.Errorf("got %v", got)
	}
}

func TestHasAddressOf(t *testing.T) {
	tun := prefixes("172.19.0.1/30", "fdfe::1/126")
	tests := map[string]bool{
		"172.19.0.1/24": true, "fdfe::1/64": true, "::ffff:172.19.0.1/120": true,
		"172.19.0.2/30": false, "10.0.0.1/8": false, "fdfe::2/126": false,
	}
	for text, want := range tests {
		ip, network, err := net.ParseCIDR(text)
		if err != nil {
			t.Fatal(err)
		}
		network.IP = ip
		if got := hasAddressOf([]net.Addr{&net.UnixAddr{}, network}, tun); got != want {
			t.Errorf("%s: %t", text, got)
		}
	}
	if hasAddressOf(nil, []netip.Prefix{}) {
		t.Error("nothing has an address of nothing")
	}
}

// standIn is a wall that only notes what is asked of it. It also takes the output of the guard, so that everything is in
// one list.
type standIn struct {
	mu     sync.Mutex
	log    []string
	refuse error
	warn   []string
	work   []duty
	panics bool
}

func (s *standIn) note(text string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.log = append(s.log, text)
}

func (s *standIn) Write(data []byte) (int, error) {
	s.note(strings.TrimSuffix(string(data), "\n"))
	return len(data), nil
}

func (s *standIn) raise(*settings) ([]string, error) {
	s.note("raise")
	if s.panics {
		panic("made up")
	}
	return s.warn, s.refuse
}

func (s *standIn) duties() []duty { return s.work }
func (s *standIn) lower()         { s.note("lower") }

const settingsLine = "{\"allow_lan\":true}\n"

func TestLife(t *testing.T) {
	warnings := 0
	tests := []struct {
		name  string
		input string
		open  bool // the window keeps the input open
		wall  standIn
		build error
		ends  string // the reason that comes after a minute
		sig   bool
		want  string
		code  int
	}{
		{name: "input closed", input: settingsLine, want: "raise, READY, lower"},
		{name: "line without end", input: "{}", want: "raise, READY, lower"},
		{name: "parent gone", input: settingsLine, open: true, ends: "parent exited", want: "raise, READY, lower"},
		{name: "signal", input: settingsLine, open: true, sig: true, want: "raise, READY, lower"},
		{name: "no line", input: "  ", want: "ERROR config no configuration received: EOF", code: 1},
		{name: "silence", open: true, want: "ERROR config no configuration received within 10s", code: 1},
		{name: "bad line", input: "{\"tun_name\":\"/\"}\n", want: `ERROR config invalid tun name "/"`, code: 1},
		{name: "no rights", input: settingsLine, build: fail(codePrivilege, "no rights"), want: "ERROR privilege no rights", code: 1},
		{name: "refused", input: settingsLine, wall: standIn{refuse: errors.New("two\nlines")},
			want: "raise, lower, ERROR internal two lines", code: 1},
		{name: "warnings", input: settingsLine, open: true, ends: "x",
			wall: standIn{warn: []string{"one", "two"}, work: []duty{{do: func() (string, error) {
				if warnings++; warnings > 2 {
					return "", nil
				}
				return fmt.Sprint("round ", warnings), nil
			}}}},
			want: "raise, READY, WARN one, WARN two, WARN round 1, WARN round 2, lower"},
		// The window has to hear of it before the clean-up begins.
		{name: "tampered", input: settingsLine, open: true,
			wall: standIn{work: []duty{{do: func() (string, error) { return "", fail(codeTampered, "gone\r\nfor good") }}}},
			want: "raise, READY, FAIL tampered gone  for good, lower", code: 3},
		{name: "panic in a duty", input: settingsLine, open: true,
			wall: standIn{work: []duty{{do: func() (string, error) { panic("oh") }}}},
			want: "raise, READY, FAIL internal internal error: oh, lower", code: 3},
		{name: "panic", input: settingsLine, open: true, wall: standIn{panics: true}, want: "raise, lower", code: 2},
	}
	for i := range tests {
		test := &tests[i]
		synctest.Test(t, func(t *testing.T) {
			input, window := io.Pipe()
			defer input.Close()
			go func() {
				_, _ = io.WriteString(window, test.input)
				if !test.open {
					_ = window.Close()
				}
			}()
			signals := make(chan os.Signal, 1)
			if test.sig {
				go func() { time.Sleep(time.Second); signals <- syscall.SIGTERM }()
			}
			life := life{
				input: input, output: &test.wall, signals: signals, wait: settingsWait,
				build: func() (wall, error) { return &test.wall, test.build },
				watch: func(ended chan<- string) {
					if test.ends != "" {
						go func() { time.Sleep(time.Minute); ended <- test.ends }()
					}
				},
			}
			if code := life.run(); code != test.code {
				t.Errorf("%s: exit code %d", test.name, code)
			}
			if got := strings.Join(test.wall.log, ", "); got != test.want {
				t.Errorf("%s:\n got %s\nwant %s", test.name, got, test.want)
			}
		})
	}
}

// No duty may still be at work when the wall comes down.
func TestLeaveWaitsForDuties(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		wall := &standIn{}
		wall.work = []duty{{do: func() (string, error) {
			wall.note("begin")
			time.Sleep(time.Second)
			wall.note("end")
			return "", nil
		}}}
		p := newPost(wall)
		if err := p.man(&settings{}); err != nil {
			t.Fatal(err)
		}
		time.Sleep(roundTime + time.Second/2)
		p.leave()
		p.leave()
		if got := strings.Join(wall.log, " "); got != "raise begin end lower lower" {
			t.Errorf("got %s", got)
		}
	})
}

func TestWatchProcesses(t *testing.T) {
	ended := make(chan string, 4)
	watchProcesses(0, []int{0, 1, -1}, ended)
	time.Sleep(50 * time.Millisecond)
	if len(ended) != 0 {
		t.Errorf("reported without a process to watch: %s", <-ended)
	}
	reason := waitForProcess(0x7ffffff0, "process 5")
	if !slices.Contains([]string{"process 5 not found", "process 5 exited"}, reason) {
		t.Errorf("got %q", reason)
	}
}

func TestSayWritesOneLine(t *testing.T) {
	var output bytes.Buffer
	(&life{output: &output}).say("WARN", "a\r\nb\nc")
	if output.String() != "WARN a  b c\n" {
		t.Errorf("got %q", output.String())
	}
}
