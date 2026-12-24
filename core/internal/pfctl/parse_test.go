// FenOsa · 2026-12-23 · GPL-3.0

package pfctl

import "testing"

func TestTokenIn(t *testing.T) {
	tests := map[string]string{
		"":                                     "",
		"pf enabled\nToken : 1234567890\n":     "1234567890",
		"Token: 7":                             "7",
		"No ALTQ support\nToken :  42  \nmore": "42",
		"Token : abc":                          "",
		"The Token : 5":                        "",
	}
	for output, want := range tests {
		if got := tokenIn(output); got != want {
			t.Errorf("tokenIn(%q) = %q, want %q", output, got, want)
		}
	}
}

func TestComplaint(t *testing.T) {
	stderr := "No ALTQ support in kernel\nALTQ related functions disabled\n\n  stdin:3: syntax error \npfctl: Syntax error in config file\n"
	if got, want := complaint(stderr), "stdin:3: syntax error; pfctl: Syntax error in config file"; got != want {
		t.Errorf("got %q, want %q", got, want)
	}
	if got := complaint("No ALTQ support in kernel\n"); got != "" {
		t.Errorf("only noise, but got %q", got)
	}
}

func TestHoldsNeedsPidAndToken(t *testing.T) {
	list := "PID      Process Name                 TOKEN                    TIMESTAMP\n" +
		"812      pfctl                        11111111                 1 days 00:00:01\n" +
		"977      pfctl                        22222222                 0 days 00:00:09\n"
	tests := []struct {
		ref  Reference
		want bool
	}{
		{Reference{"22222222", "977"}, true},
		{Reference{"22222222", "812"}, false}, // the number was given to somebody else
		{Reference{"2222", "977"}, false},
		{Reference{"977", "977"}, false},
		{Reference{}, false},
	}
	for _, test := range tests {
		if got := holds(list, test.ref); got != test.want {
			t.Errorf("holds(%+v) = %v", test.ref, got)
		}
	}
}
