// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	_ "embed"
	"encoding/json"
	"errors"
	"net/netip"
	"net/url"
	"strings"
	"sync"

	"golang.org/x/net/idna"
)

const (
	toDirect = "direct"
	toProxy  = "proxy"
	toBlock  = "block"
)

// Rule sends what matches any of its lists to one place.
type Rule struct {
	To      string   `json:"to"`
	Domain  []string `json:"domain,omitempty"`
	Suffix  []string `json:"suffix,omitempty"`
	Keyword []string `json:"keyword,omitempty"`
	Regex   []string `json:"regex,omitempty"`
	IP      []string `json:"ip,omitempty"`
	Sets    []string `json:"sets,omitempty"` // geosite-…, geoip-…
	Private bool     `json:"private,omitempty"`
}

func (r *Rule) isEmpty() bool {
	return len(r.Domain)+len(r.Suffix)+len(r.Keyword)+len(r.Regex)+len(r.IP)+len(r.Sets) == 0 && !r.Private
}

// add takes one entry the way Xray and Happ write it, and reports whether it means something here.
func (r *Rule) add(entry string, amongAddresses bool) bool {
	entry = strings.TrimSpace(entry)
	if entry == "" {
		return true
	}
	if strings.HasPrefix(entry, "!") || strings.Contains(entry, "@") { // "all but this", "only this part"
		return false
	}
	if isNetwork(entry) {
		r.IP = append(r.IP, entry)
		return true
	}
	kind, value, found := strings.Cut(entry, ":")
	if !found {
		if amongAddresses {
			return false
		}
		r.Keyword = append(r.Keyword, strings.ToLower(entry))
		return true
	}
	value = strings.TrimSpace(value)
	if value == "" {
		return false
	}
	lower := strings.ToLower(value)
	switch strings.ToLower(strings.TrimSpace(kind)) {
	case "domain":
		r.Suffix = append(r.Suffix, lower)
	case "full":
		r.Domain = append(r.Domain, lower)
	case "keyword":
		r.Keyword = append(r.Keyword, lower)
	case "regexp":
		r.Regex = append(r.Regex, value)
	case "geosite":
		return r.addSet("geosite-" + lower)
	case "geoip":
		if lower == "private" {
			r.Private = true
			return true
		}
		return r.addSet("geoip-" + lower)
	default:
		return false
	}
	return true
}

func (r *Rule) addSet(name string) bool {
	if setAddress(name) == "" {
		return false
	}
	r.Sets = append(r.Sets, name)
	return true
}

func isNetwork(text string) bool {
	if strings.Contains(text, "/") {
		_, err := netip.ParsePrefix(text)
		return err == nil
	}
	_, err := netip.ParseAddr(text)
	return err == nil
}

// matches are the conditions of the rule for the section "route" of sing-box. Lists of different kinds inside one rule
// of sing-box do not add up in every case, so each kind becomes a rule of its own.
func (r *Rule) matches() []object {
	var rules []object
	sites := object{}
	put := func(key string, values []string) {
		if len(values) > 0 {
			sites[key] = values
		}
	}
	put("domain", r.Domain)
	put("domain_suffix", r.Suffix)
	put("domain_keyword", r.Keyword)
	put("domain_regex", r.Regex)
	if len(sites) > 0 {
		rules = append(rules, sites)
	}
	if len(r.IP) > 0 {
		rules = append(rules, object{"ip_cidr": r.IP})
	}
	if len(r.Sets) > 0 {
		rules = append(rules, object{"rule_set": r.Sets})
	}
	if r.Private {
		rules = append(rules, object{"ip_is_private": true})
	}
	return rules
}

// siteMatches are the conditions that a name can be judged by before there is an address.
func (r *Rule) siteMatches() []object {
	names := Rule{Domain: r.Domain, Suffix: r.Suffix, Keyword: r.Keyword, Regex: r.Regex}
	for _, set := range r.Sets {
		if strings.HasPrefix(set, "geosite-") {
			names.Sets = append(names.Sets, set)
		}
	}
	return names.matches()
}

// ---- rule sets

// Names of the sets that exist, one per line. Those that are not at the usual place have their address behind the name.
//
//go:embed rulesets.txt
var ruleSetList string

var ruleSets = sync.OnceValue(func() map[string]string {
	sets := make(map[string]string)
	for _, line := range strings.Split(ruleSetList, "\n") {
		name, address, _ := strings.Cut(strings.TrimSpace(line), " ")
		if name != "" {
			sets[name] = address
		}
	}
	return sets
})

func setAddress(name string) string {
	address, found := ruleSets()[name]
	if !found {
		return ""
	}
	if address != "" {
		return address
	}
	kind, rest, _ := strings.Cut(name, "-")
	return "https://raw.githubusercontent.com/MetaCubeX/meta-rules-dat/sing/geo/" + kind + "/" + rest + ".srs"
}

const adblockSet = "adblock"
const adblockAddress = "https://raw.githubusercontent.com/217heidai/adblockfilters/dist/adblocksingbox.srs"

// ---- what providers send

// Two lists for one action, and the word that "RouteOrder" has for it. Also the order of those that it leaves out.
var happSections = []struct{ word, to, sites, addresses string }{
	{"block", toBlock, "blocksites", "blockip"},
	{"proxy", toProxy, "proxysites", "proxyip"},
	{"direct", toDirect, "directsites", "directip"},
}

// Routing is what a provider says about all servers of a subscription.
type Routing struct {
	Rules []Rule `json:"rules"`
	// OnlySelected: what no rule mentions goes past the server.
	OnlySelected bool `json:"onlySelected"`
}

// readRouting reads the header "routing": a link of Happ or its content.
func readRouting(text string) (*Routing, error) {
	text = strings.TrimSpace(text)
	if text == "" || strings.EqualFold(text, "off") {
		return nil, nil
	}
	const mark = "://routing/"
	if at := strings.Index(strings.ToLower(text), mark); at >= 0 {
		action, data, _ := strings.Cut(text[at+len(mark):], "/")
		switch strings.ToLower(strings.TrimSpace(action)) {
		case "off":
			return nil, nil
		case "add", "onadd":
		default:
			return nil, errors.New("неизвестная ссылка с правилами")
		}
		if text = strings.TrimSpace(unescape(data)); text == "" {
			return nil, nil
		}
	}
	content := []byte(text)
	if !strings.HasPrefix(text, "{") {
		decoded, ok := fromBase64(text)
		if !ok {
			return nil, errors.New("правила провайдера повреждены")
		}
		content = decoded
	}
	var raw map[string]json.RawMessage
	if err := json.Unmarshal(content, &raw); err != nil {
		return nil, errors.New("правила провайдера повреждены")
	}
	fields := make(map[string]json.RawMessage, len(raw))
	for key, value := range raw {
		fields[strings.ToLower(key)] = value
	}
	routing := &Routing{OnlySelected: strings.EqualFold(strings.Trim(string(fields["globalproxy"]), `" `), "false")}
	for _, at := range happOrder(entriesOf(fields["routeorder"], true)) {
		section := happSections[at]
		rule := Rule{To: section.to}
		for _, entry := range entriesOf(fields[section.sites], false) {
			rule.add(entry, false)
		}
		for _, entry := range entriesOf(fields[section.addresses], false) {
			rule.add(entry, true)
		}
		if !rule.isEmpty() {
			routing.Rules = append(routing.Rules, rule)
		}
	}
	return routing, nil
}

func happOrder(words []string) []int {
	var order []int
	taken := make([]bool, len(happSections))
	for _, word := range words {
		for i, section := range happSections {
			if !taken[i] && strings.EqualFold(word, section.word) {
				taken[i] = true
				order = append(order, i)
			}
		}
	}
	for i := range happSections {
		if !taken[i] {
			order = append(order, i)
		}
	}
	return order
}

// entriesOf takes an array, or one text with commas (or, for the order, with any signs between the words).
func entriesOf(value json.RawMessage, words bool) []string {
	var items []string
	if json.Unmarshal(value, &items) == nil {
		return items
	}
	var text string
	if json.Unmarshal(value, &text) != nil {
		return nil
	}
	if words {
		return strings.FieldsFunc(text, func(r rune) bool { return (r < 'a' || r > 'z') && (r < 'A' || r > 'Z') })
	}
	return strings.Split(text, ",")
}

// ---- what the user types

// site turns what the user typed into an entry of a list: "domain:…", "domain_suffix:…" or "ip_cidr:…". An address with
// a bad prefix must never become a rule for one host.
func site(text string, exact bool) (string, error) {
	bad := errors.New("Это не похоже на адрес сайта. Подойдёт example.com, ссылка или IP-адрес.")
	text = strings.TrimSpace(text)
	if text == "" || strings.ContainsAny(text, " \t\r\n") {
		return "", bad
	}
	if address, err := netip.ParseAddr(strings.Trim(text, "[]")); err == nil {
		return "ip_cidr:" + address.String(), nil
	}
	if !strings.Contains(text, "://") && strings.Contains(text, "/") {
		if first, _, _ := strings.Cut(text, "/"); isNetwork(first) {
			prefix, err := netip.ParsePrefix(text)
			if err != nil || prefix.Bits() == 0 { // all traffic has its own mode
				return "", bad
			}
			return "ip_cidr:" + prefix.Masked().String(), nil
		}
	}
	if !strings.Contains(text, "://") {
		text = "https://" + text
	}
	address, err := url.Parse(text)
	if err != nil || (address.Scheme != "http" && address.Scheme != "https") || address.User != nil || address.Hostname() == "" {
		return "", bad
	}
	host := strings.TrimSuffix(address.Hostname(), ".")
	if ip, err := netip.ParseAddr(host); err == nil {
		return "ip_cidr:" + ip.String(), nil
	}
	host = strings.TrimPrefix(host, "*.")
	host, err = idna.Lookup.ToASCII(strings.ToLower(host))
	if err != nil || !strings.Contains(host, ".") || len(host) > 253 || strings.Trim(host, "0123456789.") == "" {
		return "", bad
	}
	for _, label := range strings.Split(host, ".") {
		if label == "" || len(label) > 63 {
			return "", bad
		}
	}
	if exact {
		return "domain:" + host, nil
	}
	return "domain_suffix:" + host, nil
}

// ownRule collects the entries of one list of the user.
func ownRule(to string, entries []string) Rule {
	rule := Rule{To: to}
	for _, entry := range entries {
		kind, value, _ := strings.Cut(entry, ":")
		if value == "" {
			continue
		}
		switch kind {
		case "domain":
			rule.Domain = append(rule.Domain, value)
		case "domain_suffix":
			rule.Suffix = append(rule.Suffix, value)
		case "ip_cidr":
			rule.IP = append(rule.IP, value)
		}
	}
	return rule
}
