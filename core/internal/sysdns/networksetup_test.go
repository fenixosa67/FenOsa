// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"slices"
	"testing"
)

func TestParseServices(t *testing.T) {
	const output = `An asterisk (*) denotes that a network service is disabled.
(1) USB 10/100 LAN (2)
(Hardware Port: USB 10/100 LAN, Device: en7)

(*) Wi-Fi
(Hardware Port: Wi-Fi, Device: en0)

(3) My VPN
(Hardware Port: com.example.vpn, Device: )

`
	want := []service{{"USB 10/100 LAN (2)", "en7"}, {"Wi-Fi", "en0"}, {"My VPN", ""}}
	if got := parseServices(output); !slices.Equal(got, want) {
		t.Errorf("got %q", got)
	}
}

func TestParseServers(t *testing.T) {
	tests := []struct {
		output string
		want   []string
		fails  bool
	}{
		{"192.0.2.1\n2001:db8::1\n", []string{"192.0.2.1", "2001:db8::1"}, false},
		{"There aren't any DNS Servers set on Wi-Fi.\n", nil, false},
		{"", nil, false},
		{"Wi-Fi is not a recognized network service.\n** Error: The parameters were not valid.\n", nil, true},
	}
	for _, test := range tests {
		got, err := parseServers("Wi-Fi", test.output)
		if !slices.Equal(got, test.want) || (err != nil) != test.fails {
			t.Errorf("%q: got %q, %v", test.output, got, err)
		}
	}
}

func TestSetServersArguments(t *testing.T) {
	if got := setServersArguments("My Wi-Fi", nil); !slices.Equal(got, []string{"-setdnsservers", "My Wi-Fi", "Empty"}) {
		t.Errorf("got %q", got)
	}
	if got := setServersArguments("a", []string{"b", "c"}); !slices.Equal(got, []string{"-setdnsservers", "a", "b", "c"}) {
		t.Errorf("got %q", got)
	}
}
