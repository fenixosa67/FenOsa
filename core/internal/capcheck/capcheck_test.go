// FenOsa · 2026-12-23 · GPL-3.0

package capcheck

import (
	"bytes"
	"encoding/json"
	"errors"
	"strings"
	"testing"
)

func show(value *bool) string {
	switch {
	case value == nil:
		return "?"
	case *value:
		return "yes"
	}
	return "no"
}

func TestLinuxRights(t *testing.T) {
	denied := errors.New("denied")
	const needsRoot = "the kill switch needs the core to run as root (a setuid-root core); capabilities alone are not enough"
	tests := []struct {
		name   string
		facts  linuxFacts
		want   string // tun, net admin, kill switch
		detail string
	}{
		{"root with everything", linuxFacts{netAdmin: true, root: true}, "yes yes yes", ""},
		{"root in a tight container", linuxFacts{root: true}, "yes no no", "the core does not have CAP_NET_ADMIN"},
		{"file capabilities", linuxFacts{netAdmin: true}, "yes yes no", needsRoot},
		{"plain user", linuxFacts{tunErr: denied}, "no no no", "cannot open /dev/net/tun: denied"},
		{"plain user, open device", linuxFacts{}, "yes no no", "the core does not have CAP_NET_ADMIN"},
		{"root, capabilities unreadable", linuxFacts{capsErr: denied, root: true}, "yes ? ?",
			"cannot read the core's capabilities: denied"},
		{"user, capabilities unreadable", linuxFacts{capsErr: denied}, "yes ? no",
			"cannot read the core's capabilities: denied"},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			got := test.facts.rights()
			flags := strings.Join([]string{show(got.TunDevice), show(got.NetAdmin), show(got.KillSwitch)}, " ")
			if flags != test.want || got.Detail != test.detail {
				t.Errorf("got %q %q, want %q %q", flags, got.Detail, test.want, test.detail)
			}
		})
	}
}

func TestDarwinRights(t *testing.T) {
	if got := darwinRights(true); show(got.KillSwitch) != "yes" || got.Detail != "" || got.TunDevice != nil {
		t.Errorf("root: %+v", got)
	}
	if got := darwinRights(false); show(got.KillSwitch) != "no" || !strings.Contains(got.Detail, "setuid-root core") {
		t.Errorf("user: %+v", got)
	}
}

func TestPrintIsOneJSONLine(t *testing.T) {
	var out bytes.Buffer
	if err := Print(&out); err != nil {
		t.Fatal(err)
	}
	if strings.Count(out.String(), "\n") != 1 || !strings.HasSuffix(out.String(), "}\n") {
		t.Errorf("not one line: %q", out.String())
	}
	var fields map[string]any
	if err := json.Unmarshal(out.Bytes(), &fields); err != nil {
		t.Fatal(err)
	}
	for _, key := range []string{"tun_device", "net_admin", "kill_switch_privilege", "detail", "euid", "ruid", "setuid",
		"kernel", "nftables", "nftables_error"} {
		if _, ok := fields[key]; !ok {
			t.Errorf("%s is missing", key)
		}
	}
}

func TestContainsAll(t *testing.T) {
	tests := []struct {
		held   uint64
		wanted []uint
		want   bool
	}{
		{0, nil, true},
		{0, []uint{0}, false},
		{1 << 12, []uint{12}, true},
		{1 << 12, []uint{12, 13}, false},
		{1<<12 | 1<<13 | 1<<40, []uint{12, 13, 40}, true},
		{1 << 40, []uint{8}, false},
	}
	for _, test := range tests {
		if got := containsAll(test.held, test.wanted); got != test.want {
			t.Errorf("%#x has %v: %v", test.held, test.wanted, got)
		}
	}
}
