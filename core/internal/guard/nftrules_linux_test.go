// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"testing"

	"github.com/sagernet/nftables"
	"github.com/sagernet/nftables/expr"
)

func verdict(rule statement) expr.VerdictKind {
	return rule[len(rule)-1].(*expr.Verdict).Kind
}

func TestNFTRules(t *testing.T) {
	table := &nftables.Table{Name: "test"}
	tests := []struct {
		name     string
		settings settings
		sets     int
		leaving  int
		forward  int
		drops    int
	}{
		{"bare", settings{}, 0, 8, 0, 0},
		{"tun", settings{tunName: "fenosa-tun"}, 0, 10, 2, 0},
		{"tun, bridge and API", settings{tunName: "fenosa-tun", bridgeName: "br", apiPort: 9090}, 0, 13, 4, 0},
		{"local network", settings{allowLAN: true}, 3, 14, 6, 4},
	}
	for _, test := range tests {
		rules, err := newNFTRules(table, &test.settings)
		if err != nil {
			t.Fatal(err)
		}
		leaving, forward := rules.chains[0].rules, rules.chains[1].rules
		if len(rules.sets) != test.sets || len(leaving) != test.leaving || len(forward) != test.forward {
			t.Errorf("%s: %d sets, %d and %d rules", test.name, len(rules.sets), len(leaving), len(forward))
		}
		for _, chain := range rules.chains {
			drops, accepted := 0, false
			for i, rule := range chain.rules {
				if len(rule) < 2 {
					t.Errorf("%s: rule %d of %s has no condition", test.name, i, chain.name)
				}
				if verdict(rule) == expr.VerdictDrop {
					drops++
					accepted = false
				} else {
					accepted = true
				}
			}
			if drops != test.drops || len(chain.rules) > 0 && !accepted {
				t.Errorf("%s: %d drops in %s", test.name, drops, chain.name)
			}
		}
	}
}

func TestInterfaceNames(t *testing.T) {
	whole := interfaceIs(expr.MetaKeyOIFNAME, "tun0")[1].(*expr.Cmp).Data
	begin := interfaceBegins(expr.MetaKeyOIFNAME, "tun0")[1].(*expr.Cmp).Data
	if len(whole) != 16 || string(begin) != "tun0" {
		t.Errorf("got %q and %q", whole, begin)
	}
}
