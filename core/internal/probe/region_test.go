// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"strings"
	"testing"
)

func TestRegionsAreCodesOfTwoLetters(t *testing.T) {
	for given, want := range map[string]string{
		"DE": "DE", "de": "DE", " de\n": "DE", "DEU": "DE", "gbr": "GB",
		"": "", "XX": "", "ZZ": "", "EU": "", "T1": "", "D": "", "Germany": "",
	} {
		if got := normalizeRegion(given); got != want {
			t.Errorf("normalizeRegion(%q) = %q, want %q", given, got, want)
		}
	}
}

func TestEveryCountryHasTwoCodesOfItsOwn(t *testing.T) {
	seen := make(map[string]bool)
	for _, country := range strings.Fields(countries) {
		short, long, _ := strings.Cut(country, "-")
		if len(short) != 2 || len(long) != 3 || seen[short] || seen[long] {
			t.Errorf("%s is not a new pair of codes", country)
		}
		seen[short], seen[long] = true, true
	}
	if want := 250; len(seen) != 2*want {
		t.Errorf("%d countries, want %d", len(seen)/2, want)
	}
}
