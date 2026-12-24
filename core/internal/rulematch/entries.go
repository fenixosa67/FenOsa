// FenOsa · 2026-12-23 · GPL-3.0

// Package rulematch names the value of a route rule that a connection matched. sing-box's own text for a rule keeps only
// the first three values of every list, so it cannot say which of a thousand domains it was.
package rulematch

import (
	"strings"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	R "github.com/sagernet/sing-box/route/rule"
	"github.com/sagernet/sing/common/json/badoption"
)

// Entry is a single value of a rule, matched by the item sing-box itself would build for it.
type Entry struct {
	field string
	item  R.RuleItem
}

type entryList []Entry

// Entries takes a rule apart into its values. A logical or an inverted rule gives none: no single value is behind its match.
func Entries(rule option.Rule, ruleSet func(tag string) (adapter.RuleSet, bool)) []Entry {
	fields := rule.DefaultOptions.RawDefaultRule
	if (rule.Type != "" && rule.Type != C.RuleTypeDefault) || fields.Invert {
		return nil
	}

	var list entryList
	addEach(&list, "domain", fields.Domain, func(domain string) (*R.DomainItem, error) {
		return R.NewDomainItem([]string{domain}, nil)
	})
	addEach(&list, "domain_suffix", fields.DomainSuffix, func(suffix string) (*R.DomainItem, error) {
		return R.NewDomainItem(nil, []string{suffix})
	})
	addEach(&list, "domain_keyword", fields.DomainKeyword, always(R.NewDomainKeywordItem))
	addEach(&list, "domain_regex", fields.DomainRegex, single(R.NewDomainRegexItem))
	addEach(&list, "ip_cidr", fields.IPCIDR, func(prefix *badoption.Prefixable) (*R.IPCIDRItem, error) {
		return R.NewIPCIDRItem(false, []*badoption.Prefixable{prefix})
	})
	if fields.IPIsPrivate {
		list = append(list, Entry{"ip_is_private", R.NewIPIsPrivateItem(false)})
	}
	for _, tag := range fields.RuleSet {
		if set, found := ruleSet(tag); found {
			list = append(list, Entry{"rule_set", namedSet{tag, set, fields.RuleSetIPCIDRMatchSource}})
		}
	}
	addEach(&list, "process_name", fields.ProcessName, always(R.NewProcessItem))
	addEach(&list, "process_path", fields.ProcessPath, always(R.NewProcessPathItem))
	addEach(&list, "process_path_regex", fields.ProcessPathRegex, single(R.NewProcessPathRegexItem))
	// A connection has package names on Android alone; anywhere else these two never match.
	addEach(&list, "package_name", fields.PackageName, always(R.NewPackageNameItem))
	addEach(&list, "package_name_regex", fields.PackageNameRegex, single(R.NewPackageNameRegexItem))
	return list
}

// addEach skips a value that sing-box cannot build an item for.
func addEach[V any, I R.RuleItem](list *entryList, field string, values []V, build func(V) (I, error)) {
	for _, value := range values {
		if item, err := build(value); err == nil {
			*list = append(*list, Entry{field, item})
		}
	}
}

// single makes a constructor that takes a list take one value.
func single[I R.RuleItem](build func([]string) (I, error)) func(string) (I, error) {
	return func(value string) (I, error) { return build([]string{value}) }
}

func always[I R.RuleItem](build func([]string) I) func(string) (I, error) {
	return func(value string) (I, error) { return build([]string{value}), nil }
}

// Matched names the first matching value of every field, for example "domain_suffix=github.com process_name=chrome.exe".
func Matched(entries []Entry, metadata adapter.InboundContext) string {
	metadata.ResetRuleCache()
	var names []string
	done := ""
	for _, entry := range entries {
		// The entries of a field stand next to each other.
		if entry.field != done && entry.item.Match(&metadata) {
			names = append(names, entry.item.String())
			done = entry.field
		}
	}
	return strings.Join(names, " ")
}

// namedSet asks one rule set the way sing-box's rule_set item asks each of its sets.
type namedSet struct {
	tag         string
	set         adapter.RuleSet
	matchSource bool
}

func (s namedSet) Match(metadata *adapter.InboundContext) bool {
	own := *metadata
	own.ResetRuleCache()
	own.IPCIDRMatchSource = s.matchSource
	return s.set.Match(&own)
}

func (s namedSet) String() string {
	return "rule_set=" + s.tag
}
