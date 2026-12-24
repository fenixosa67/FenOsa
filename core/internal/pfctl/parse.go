// FenOsa · 2026-12-23 · GPL-3.0

// Package pfctl drives macOS's packet filter through /sbin/pfctl, for the kill switch and for the DNS redirect.
package pfctl

import (
	"regexp"
	"slices"
	"strings"
)

// RootAnchor is the parent whose children the stock /etc/pf.conf evaluates, for filter rules and redirects alike.
const RootAnchor = "com.apple"

var tokenLine = regexp.MustCompile(`(?m)^Token\s*:\s*(\d+)\s*$`)

// tokenIn finds the reference that "pfctl -E" prints; it is empty when there is none.
func tokenIn(output string) string {
	if found := tokenLine.FindStringSubmatch(output); found != nil {
		return found[1]
	}
	return ""
}

// complaint is stderr on one line, without the ALTQ notes that pfctl prints on every run.
func complaint(stderr string) string {
	var kept []string
	for line := range strings.Lines(stderr) {
		if line = strings.TrimSpace(line); line != "" && !strings.Contains(line, "ALTQ") {
			kept = append(kept, line)
		}
	}
	return strings.Join(kept, "; ")
}

// holds looks for the reference in "pfctl -s References", under the process that took it.
func holds(references string, ref Reference) bool {
	for line := range strings.Lines(references) {
		columns := strings.Fields(line)
		if len(columns) >= 3 && columns[0] == ref.PID && slices.Contains(columns[1:], ref.Token) {
			return true
		}
	}
	return false
}
