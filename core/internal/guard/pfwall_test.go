// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"errors"
	"fmt"
	"io/fs"
	"maps"
	"net/netip"
	"slices"
	"strings"
	"testing"

	"FenOsaCore/internal/pfctl"
)

// fakeMac behaves like the parts of macOS that the wall uses, notes each step, and fails when it is told to.
type fakeMac struct {
	trace      []string
	notRoot    bool
	enabled    bool
	main       string
	anchors    map[string]string
	references map[string]string
	locks      map[string]*fakeLockFile
	interfaces []string
	taken      int
	guards     int
	fails      func(step string) error
}

type fakeLockFile struct {
	content string
	held    bool
	links   int
}

const appleRules = "scrub-anchor \"com.apple/*\" all fragment reassemble\nanchor \"com.apple/*\" all\n"

func newFakeMac() *fakeMac {
	return &fakeMac{main: appleRules, anchors: map[string]string{}, references: map[string]string{}, locks: map[string]*fakeLockFile{}}
}

func (m *fakeMac) step(format string, args ...any) error {
	step := fmt.Sprintf(format, args...)
	m.trace = append(m.trace, step)
	if m.fails == nil {
		return nil
	}
	err := m.fails(step)
	if err != nil {
		m.trace = append(m.trace, "  failed: "+err.Error())
	}
	return err
}

func (m *fakeMac) root() bool { return !m.notRoot }

func (m *fakeMac) pfctl(stdin []byte, args ...string) (string, error) {
	command := strings.Join(args, " ")
	if err := m.step("pfctl %s %q", command, stdin); err != nil {
		return "", err
	}
	anchor := ""
	if at := slices.Index(args, "-a"); at >= 0 {
		anchor = args[at+1]
	}
	switch {
	case strings.HasSuffix(command, "-f -"):
		m.anchors[anchor] = string(stdin)
	case strings.HasSuffix(command, "-s Anchors"):
		var names strings.Builder
		for _, name := range slices.Sorted(maps.Keys(m.anchors)) {
			names.WriteString("  " + name + "\n")
		}
		return names.String() + "  com.apple/200.AirDrop\n  com.apple/000.fenosa-guard.XYZ\n", nil
	case strings.HasSuffix(command, "-s rules"):
		if anchor != "" {
			return m.anchors[anchor], nil
		}
		return m.main, nil
	case command == "-s info":
		if m.enabled {
			return "Status: Enabled for 0 days\n", nil
		}
		return "Status: Disabled\n", nil
	case command == "-F states":
	default:
		panic("the fake Mac does not know pfctl " + command)
	}
	return "", nil
}

func (m *fakeMac) enable() (pfctl.Reference, error) {
	err := m.step("enable")
	if err != nil && !strings.Contains(err.Error(), "half") {
		return pfctl.Reference{}, err
	}
	m.taken++
	m.enabled = true
	reference := pfctl.Reference{Token: fmt.Sprint(1000 + m.taken), PID: fmt.Sprint(50 + m.taken)}
	m.references[reference.Token] = reference.PID
	return reference, err
}

func (m *fakeMac) release(reference pfctl.Reference) error {
	if err := m.step("release %s %s", reference.Token, reference.PID); err != nil {
		return err
	}
	if m.references[reference.Token] != reference.PID {
		return errors.New("not held")
	}
	delete(m.references, reference.Token)
	m.enabled = len(m.references) > 0
	return nil
}

func (m *fakeMac) flush(anchor string) error {
	if err := m.step("flush %s", anchor); err != nil {
		return err
	}
	delete(m.anchors, anchor)
	return nil
}

func (m *fakeMac) newID() (string, error) {
	if err := m.step("random"); err != nil {
		return "", err
	}
	m.guards++
	return fmt.Sprintf("%08x", 0xabc0+m.guards), nil
}

func (m *fakeMac) tuns(prefixes []netip.Prefix) ([]string, error) {
	if len(prefixes) == 0 {
		return nil, nil
	}
	if err := m.step("interfaces"); err != nil {
		return nil, err
	}
	return slices.Clone(m.interfaces), nil
}

func (m *fakeMac) makeLock(id string) (pfLock, error) {
	if err := m.step("create %s", id); err != nil {
		return nil, err
	}
	m.locks[id] = &fakeLockFile{links: 1}
	return &fakeLock{mac: m, id: id, file: m.locks[id]}, nil
}

func (m *fakeMac) openLock(id string) (pfLock, error) {
	if err := m.step("open %s", id); err != nil {
		return nil, err
	}
	file, found := m.locks[id]
	if !found {
		return nil, fs.ErrNotExist
	}
	return &fakeLock{mac: m, id: id, file: file}, nil
}

type fakeLock struct {
	mac  *fakeMac
	id   string
	file *fakeLockFile
	mine bool
}

func (l *fakeLock) name() string { return "/var/run/fenosa-guard." + l.id + ".lock" }

func (l *fakeLock) take() error {
	if err := l.mac.step("take %s", l.id); err != nil {
		return err
	}
	if l.file.held {
		return errLockHeld
	}
	l.file.held, l.mine = true, true
	return nil
}

func (l *fakeLock) exists() bool { return l.mac.step("exists %s", l.id) == nil && l.file.links > 0 }

func (l *fakeLock) write(text string) error {
	if err := l.mac.step("write %s %q", l.id, text); err != nil {
		return err
	}
	l.file.content += text
	return nil
}

func (l *fakeLock) read() string { return l.file.content }

func (l *fakeLock) remove() error {
	if err := l.mac.step("remove %s", l.id); err != nil {
		return err
	}
	l.file.links = 0
	delete(l.mac.locks, l.id)
	return nil
}

func (l *fakeLock) close() {
	_ = l.mac.step("close %s", l.id)
	if l.mine {
		l.file.held, l.mine = false, false
	}
}

// die is what the kernel does for a guard that was killed: its lock is free, everything else stays.
func (w *pfWall) die(mac *fakeMac) {
	if w.lock != nil {
		mac.locks[w.id].held = false
	}
}

var macSettings = &settings{tunPrefixes: prefixes("172.19.0.1/30")}

func TestPFWallOrder(t *testing.T) {
	mac := newFakeMac()
	mac.interfaces = []string{"utun4"}
	wall := &pfWall{system: mac}
	if _, err := wall.raise(macSettings); err != nil {
		t.Fatal(err)
	}
	rules := mac.anchors["com.apple/000.fenosa-guard.0000abc1"]
	if rules != pfRules(macSettings, []string{"utun4"}) {
		t.Errorf("loaded %q", rules)
	}
	for i, step := range mac.trace {
		mac.trace[i], _, _ = strings.Cut(step, " \"")
	}
	want := []string{
		"random", "create 0000abc1", "take 0000abc1", "enable", "write 0000abc1", "interfaces",
		"pfctl -o none -a com.apple/000.fenosa-guard.0000abc1 -f -", "pfctl -s rules", "pfctl -F states", "pfctl -a com.apple -s Anchors",
	}
	if !slices.Equal(mac.trace, want) {
		t.Errorf("steps:\n%s", strings.Join(mac.trace, "\n"))
	}
	mac.trace = nil
	wall.lower()
	wall.lower()
	want = []string{"flush com.apple/000.fenosa-guard.0000abc1", "release 1001 51", "remove 0000abc1", "close 0000abc1"}
	if !slices.Equal(mac.trace, want) {
		t.Errorf("steps:\n%s", strings.Join(mac.trace, "\n"))
	}
}

func TestPFWallKeepsStates(t *testing.T) {
	tests := []struct {
		name   string
		before func(mac *fakeMac, other *pfWall)
		keep   bool
		want   bool
	}{
		{"not asked to", func(*fakeMac, *pfWall) {}, false, false},
		{"other guard blocks", func(*fakeMac, *pfWall) {}, true, true},
		{"other guard died", func(mac *fakeMac, other *pfWall) { other.die(mac) }, true, false},
		{"other guard ended", func(_ *fakeMac, other *pfWall) { other.lower() }, true, false},
		{"its rules are gone", func(mac *fakeMac, other *pfWall) { mac.anchors[other.anchor()] = "\n" }, true, false},
	}
	for _, test := range tests {
		mac := newFakeMac()
		other := &pfWall{system: mac}
		if _, err := other.raise(macSettings); err != nil {
			t.Fatal(err)
		}
		test.before(mac, other)
		mac.trace = nil
		if _, err := (&pfWall{system: mac}).raise(&settings{keepStates: test.keep}); err != nil {
			t.Fatal(err)
		}
		if kept := !slices.Contains(mac.trace, `pfctl -F states ""`); kept != test.want {
			t.Errorf("%s: kept %t", test.name, kept)
		}
	}
}

func TestPFWallNeedsAppleAnchors(t *testing.T) {
	mac := newFakeMac()
	mac.main = "pass all\nanchor \"com.example/*\" all\n"
	wall := &pfWall{system: mac}
	_, err := wall.raise(macSettings)
	if err == nil || codeOf(err) != codeUnsupported {
		t.Errorf("got %v", err)
	}
	wall.lower()
	mac.empty(t, "after the refusal")
}

func (m *fakeMac) empty(t *testing.T, when string) {
	t.Helper()
	if len(m.anchors) > 0 || len(m.references) > 0 || len(m.locks) > 0 {
		t.Errorf("%s there is still %v, %v, %v", when, m.anchors, m.references, m.locks)
	}
}

// Whatever step fails, lower takes everything back. After a kill the next clean-up finds all that belongs to loaded rules.
func TestPFWallLeavesNothingBehind(t *testing.T) {
	for failing := range 12 {
		for _, killed := range []bool{false, true} {
			mac := newFakeMac()
			step := 0
			mac.fails = func(string) error {
				if step++; step == failing {
					return errors.New("half done")
				}
				return nil
			}
			wall := &pfWall{system: mac}
			_, err := wall.raise(macSettings)
			mac.fails = nil
			if killed {
				wall.die(mac)
				loaded := len(mac.anchors) > 0
				clearStale(mac, "")
				if loaded {
					mac.empty(t, fmt.Sprintf("killed after step %d failed (%v)", failing, err))
				}
				if len(mac.anchors) > 0 {
					t.Errorf("killed after step %d failed: still blocked by %v", failing, mac.anchors)
				}
				continue
			}
			wall.lower()
			mac.empty(t, fmt.Sprintf("after step %d failed (%v)", failing, err))
		}
	}
}

func TestClearStaleSparesTheLiving(t *testing.T) {
	mac := newFakeMac()
	living, dead := &pfWall{system: mac}, &pfWall{system: mac}
	for _, wall := range []*pfWall{living, dead} {
		if _, err := wall.raise(macSettings); err != nil {
			t.Fatal(err)
		}
	}
	mac.anchors[pfPrefix+"00000bad"] = "block all" // without a lock file
	dead.die(mac)
	mac.notRoot = true
	clearStale(mac, "")
	if len(mac.anchors) != 3 {
		t.Error("cleared without being root")
	}
	mac.notRoot = false
	clearStale(mac, "")
	if len(mac.anchors) != 1 || mac.anchors[living.anchor()] == "" || len(mac.references) != 1 || !mac.enabled {
		t.Errorf("left: %v, %v", mac.anchors, mac.references)
	}
}

func TestPFWallFollowsTun(t *testing.T) {
	mac := newFakeMac()
	wall := &pfWall{system: mac}
	if _, err := wall.raise(macSettings); err != nil {
		t.Fatal(err)
	}
	follow := func(want string) {
		t.Helper()
		if warning, err := wall.followTun(); warning != want || err != nil {
			t.Errorf("got %q, %v", warning, err)
		}
	}
	follow("")
	mac.interfaces = []string{"utun7"}
	mac.fails = func(step string) error {
		if strings.Contains(step, "-f -") {
			return errors.New("busy")
		}
		return nil
	}
	follow("the kill switch could not follow the tun interface: busy")
	follow("")
	mac.fails = nil
	follow("")
	if !strings.Contains(mac.anchors[wall.anchor()], "on utun7 all") {
		t.Error("the new tun is not in the rules")
	}
}

func TestPFWallCheck(t *testing.T) {
	mac := newFakeMac()
	wall := &pfWall{system: mac}
	if _, err := wall.raise(macSettings); err != nil {
		t.Fatal(err)
	}
	unclear := func(string) error { return fmt.Errorf("pfctl: %w", pfctl.ErrIncomplete) }
	check := func(name string, holds bool) {
		t.Helper()
		if _, err := wall.check(); (err == nil) != holds || err != nil && codeOf(err) != codeTampered {
			t.Errorf("%s: %v", name, err)
		}
	}
	check("fresh", true)
	mac.fails = unclear
	check("first time without a result", true)
	mac.fails = nil
	check("fine again", true)
	mac.fails = unclear
	check("another first time", true)
	check("second time in a row", false)
	mac.fails = nil
	check("rules in place", true)
	mac.main = ""
	check("main rules changed", false)
	mac.main = appleRules
	mac.enabled = false
	check("pf switched off", false)
	mac.enabled = true
	mac.anchors[wall.anchor()] = " \n"
	check("anchor emptied", false)
}

func TestPFRules(t *testing.T) {
	const want = `pass out quick on lo0 all no state
pass out quick on utun3 all no state
pass out quick inet proto udp from any port 68 to any port 67 no state
pass out quick inet6 proto udp from any port 546 to any port 547 no state
pass out quick inet6 proto 58 all icmp6-type { 130 131 132 133 134 135 136 137 143 } no state
pass out quick inet proto 2 from any to 224.0.0.0/4 no state
pass out quick inet proto tcp from any to { 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 169.254.0.0/16 224.0.0.0/4 255.255.255.255/32 } port { 53 853 } group 1950896719 flags S/SA keep state
pass out quick inet proto udp from any to { 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 169.254.0.0/16 224.0.0.0/4 255.255.255.255/32 } port { 53 853 } group 1950896719 keep state
block drop out quick inet proto { tcp udp } from any to { 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 169.254.0.0/16 224.0.0.0/4 255.255.255.255/32 } port { 53 853 }
pass out quick inet from any to { 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 169.254.0.0/16 224.0.0.0/4 255.255.255.255/32 } no state
pass out quick inet6 proto tcp from any to { fe80::/10 fc00::/7 ff00::/8 } port { 53 853 } group 1950896719 flags S/SA keep state
pass out quick inet6 proto udp from any to { fe80::/10 fc00::/7 ff00::/8 } port { 53 853 } group 1950896719 keep state
block drop out quick inet6 proto { tcp udp } from any to { fe80::/10 fc00::/7 ff00::/8 } port { 53 853 }
pass out quick inet6 from any to { fe80::/10 fc00::/7 ff00::/8 } no state
pass out quick proto tcp from any to any port 0:65535 group 1950896719 flags S/SA keep state
pass out quick proto udp from any to any port 0:65535 group 1950896719 keep state
pass in quick proto tcp from any to any port 9090 keep state
block drop out quick all
`
	if got := pfRules(&settings{allowLAN: true, apiPort: 9090}, []string{"utun3"}); got != want {
		t.Errorf("got:\n%s", got)
	}
	if got := pfRules(&settings{}, nil); strings.Contains(got, "192.168") || !strings.HasSuffix(got, "\nblock drop out quick all\n") {
		t.Errorf("got:\n%s", got)
	}
}
