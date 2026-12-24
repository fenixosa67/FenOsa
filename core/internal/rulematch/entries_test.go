// FenOsa · 2026-12-23 · GPL-3.0

package rulematch

import (
	"context"
	"testing"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/common/json"
	M "github.com/sagernet/sing/common/metadata"
)

// portSet is a rule set that matches one destination port, and tells what it was asked with.
type portSet struct {
	adapter.RuleSet
	port        uint16
	matchSource *bool
}

func (s portSet) Match(metadata *adapter.InboundContext) bool {
	*s.matchSource = metadata.IPCIDRMatchSource
	return metadata.Destination.Port == s.port
}

func ruleOf(t *testing.T, text string) option.Rule {
	t.Helper()
	rule, err := json.UnmarshalExtendedContext[option.Rule](context.Background(), []byte(text))
	if err != nil {
		t.Fatal(text, err)
	}
	return rule
}

func TestMatched(t *testing.T) {
	var matchSource bool
	sets := map[string]adapter.RuleSet{"web": portSet{port: 443, matchSource: &matchSource}, "mail": portSet{port: 25, matchSource: &matchSource}}
	find := func(tag string) (adapter.RuleSet, bool) {
		set, found := sets[tag]
		return set, found
	}
	site := adapter.InboundContext{
		Destination: M.ParseSocksaddrHostPort("www.github.com", 443),
		Domain:      "www.github.com",
		ProcessInfo: &adapter.ConnectionOwner{ProcessPaths: []string{`/opt/app/chrome`}},
	}
	address := adapter.InboundContext{Destination: M.ParseSocksaddrHostPort("192.168.1.7", 25)}

	for _, test := range []struct {
		name     string
		rule     string
		metadata adapter.InboundContext
		want     string
	}{
		{"past the third value", `{"domain_suffix": ["a", "b", "c", "d", "github.com"]}`, site, "domain_suffix=github.com"},
		{"the first of two", `{"domain_keyword": ["x", "git", "hub"]}`, site, "domain_keyword=git"},
		{"one per field", `{"domain": ["www.github.com"], "domain_regex": ["^www"], "process_name": ["curl", "chrome"]}`, site, "domain=www.github.com domain_regex=^www process_name=chrome"},
		{"address", `{"ip_cidr": ["10.0.0.0/8", "192.168.0.0/16"], "ip_is_private": true}`, address, "ip_cidr=192.168.0.0/16 ip_is_private=true"},
		{"rule set", `{"rule_set": ["gone", "mail", "web"]}`, site, "rule_set=web"},
		{"nothing", `{"domain": ["example.org"]}`, site, ""},
		{"inverted", `{"domain": ["example.org"], "invert": true}`, site, ""},
		{"logical", `{"type": "logical", "mode": "and", "rules": [{"domain": ["www.github.com"]}]}`, site, ""},
	} {
		if got := Matched(Entries(ruleOf(t, test.rule), find), test.metadata); got != test.want {
			t.Errorf("%s: %q, want %q", test.name, got, test.want)
		}
	}

	Matched(Entries(ruleOf(t, `{"rule_set": ["web"], "rule_set_ip_cidr_match_source": true}`), find), site)
	if !matchSource {
		t.Error("the set was not asked about the source address")
	}
}

func TestEntriesSkipsWhatCannotBeBuilt(t *testing.T) {
	rule := option.Rule{DefaultOptions: option.DefaultRule{RawDefaultRule: option.RawDefaultRule{DomainRegex: []string{"(", "ok"}}}}
	if entries := Entries(rule, nil); len(entries) != 1 {
		t.Errorf("%d entries", len(entries))
	}
}
