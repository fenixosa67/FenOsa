// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"net/netip"
	"slices"

	"github.com/sagernet/nftables"
	"github.com/sagernet/nftables/binaryutil"
	"github.com/sagernet/nftables/expr"
	"go4.org/netipx"
	"golang.org/x/sys/unix"
)

// nftRules is the whole table, ready to be sent.
type nftRules struct {
	table  *nftables.Table
	sets   []nftSet
	chains []nftChain
}

type nftSet struct {
	*nftables.Set
	elements []nftables.SetElement
}

type nftChain struct {
	name  string
	hook  *nftables.ChainHook
	rules []statement
}

// statement is what nft would write on one line: some comparisons, and then what to do.
type statement []expr.Any

// lanFamily is the local network in one of the two address families.
type lanFamily struct {
	version, from, to statement
}

func newNFTRules(table *nftables.Table, settings *settings) (*nftRules, error) {
	rules := &nftRules{table: table}
	var toLAN, withinLAN []statement
	if settings.allowLAN {
		var err error
		if rules.sets, err = lanSets(table); err != nil {
			return nil, err
		}
		toLAN, withinLAN = lanStatements(rules.sets)
	}
	interfaces := tunnelStatements(settings)

	// Postrouting and not output: what output sees as the interface may change afterwards, when a packet is routed anew.
	// Forwarded packets come through postrouting too, so the interfaces are in both chains.
	leaving := slices.Concat(
		[]statement{accept(interfaceIs(expr.MetaKeyOIFNAME, "lo"))},
		interfaces, ownStatements(), linkStatements(), apiStatements(settings.apiPort),
		// After the interfaces: the Tun has addresses of a local network itself.
		toLAN,
	)
	rules.chains = []nftChain{
		{"postrouting", nftables.ChainHookPostrouting, leaving},
		{"forward", nftables.ChainHookForward, slices.Concat(interfaces, withinLAN)},
	}
	return rules, nil
}

// queue puts everything into the next batch, which the kernel accepts or refuses as a whole.
func (r *nftRules) queue(conn *nftables.Conn) error {
	conn.CreateTable(r.table)
	for _, set := range r.sets {
		if err := conn.AddSet(set.Set, set.elements); err != nil {
			return err
		}
	}
	chains := make([]*nftables.Chain, len(r.chains))
	for i, chain := range r.chains {
		refuse := nftables.ChainPolicyDrop
		chains[i] = conn.AddChain(&nftables.Chain{
			Name:     chain.name,
			Table:    r.table,
			Type:     nftables.ChainTypeFilter,
			Hooknum:  chain.hook,
			Priority: nftables.ChainPriorityFilter,
			Policy:   &refuse,
		})
	}
	for i, chain := range r.chains {
		for _, rule := range chain.rules {
			conn.AddRule(&nftables.Rule{Table: r.table, Chain: chains[i], Exprs: rule})
		}
	}
	return nil
}

// tunnelStatements let through what goes into FenOsa's own interfaces or comes out of them.
func tunnelStatements(settings *settings) []statement {
	var rules []statement
	if name := settings.tunName; name != "" {
		rules = append(rules,
			accept(interfaceIs(expr.MetaKeyIIFNAME, name)),
			accept(interfaceIs(expr.MetaKeyOIFNAME, name)))
	}
	if name := settings.bridgeName; name != "" {
		rules = append(rules,
			accept(interfaceBegins(expr.MetaKeyIIFNAME, name)),
			accept(interfaceBegins(expr.MetaKeyOIFNAME, name)))
	}
	return rules
}

// ownStatements know FenOsa's sockets by their group. After a socket is closed the kernel still sends for it, without
// knowing the group any more. So the first packet puts a label on the connection. A mark would not do, sing-box's
// auto_redirect uses the whole of it.
func ownStatements() []statement {
	return []statement{
		accept(connectionLabelled()),
		accept(meta(expr.MetaKeySKGID, binaryutil.NativeEndian.PutUint32(GID)), labelConnection()),
	}
}

// linkStatements keep the computer itself on the network: addresses, neighbours and multicast groups.
func linkStatements() []statement {
	icmp6 := join(ipVersion(unix.NFPROTO_IPV6), protocol(unix.IPPROTO_ICMPV6), payload(expr.PayloadBaseTransportHeader, 0, 1))
	return []statement{
		accept(ipVersion(unix.NFPROTO_IPV4), protocol(unix.IPPROTO_UDP), sourcePort(68), destinationPort(67)),
		accept(ipVersion(unix.NFPROTO_IPV6), protocol(unix.IPPROTO_UDP), sourcePort(546), destinationPort(547)),
		// 130 to 137 are multicast listeners and neighbour discovery, 143 is the newer listener report.
		accept(icmp6, statement{&expr.Range{Op: expr.CmpOpEq, Register: 1, FromData: []byte{130}, ToData: []byte{137}}}),
		accept(icmp6, equals(143)),
		accept(ipVersion(unix.NFPROTO_IPV4), protocol(unix.IPPROTO_IGMP)),
	}
}

// apiStatements pass answers only. A program on this computer that opened a connection from the port of the API would
// be sending in the original direction.
func apiStatements(port uint16) []statement {
	if port == 0 {
		return nil
	}
	const reply = 1 // IP_CT_DIR_REPLY
	return []statement{accept(protocol(unix.IPPROTO_TCP), sourcePort(port),
		statement{&expr.Ct{Key: expr.CtKeyDIRECTION, Register: 1}}, equals(reply))}
}

func lanSets(table *nftables.Table) ([]nftSet, error) {
	addresses4, err := intervals(lan4)
	if err != nil {
		return nil, err
	}
	addresses6, err := intervals(lan6)
	if err != nil {
		return nil, err
	}
	var ports []nftables.SetElement
	for _, port := range lanDNSPorts {
		ports = append(ports, nftables.SetElement{Key: binaryutil.BigEndian.PutUint16(port)})
	}
	// The rules in the same batch refer to the sets by these numbers.
	return []nftSet{
		{&nftables.Set{Table: table, ID: 1, Name: "lan4", KeyType: nftables.TypeIPAddr, Interval: true}, addresses4},
		{&nftables.Set{Table: table, ID: 2, Name: "lan6", KeyType: nftables.TypeIP6Addr, Interval: true}, addresses6},
		{&nftables.Set{Table: table, ID: 3, Name: "lan_dns_ports", KeyType: nftables.TypeInetService}, ports},
	}, nil
}

// lanStatements takes the sets of lanSets. DNS is refused before the rest is allowed.
func lanStatements(sets []nftSet) (toLAN, withinLAN []statement) {
	families := []lanFamily{
		{ipVersion(unix.NFPROTO_IPV4), addressIn(12, 4, sets[0]), addressIn(16, 4, sets[0])},
		{ipVersion(unix.NFPROTO_IPV6), addressIn(8, 16, sets[1]), addressIn(24, 16, sets[1])},
	}
	dnsPort := join(payload(expr.PayloadBaseTransportHeader, 2, 2), in(sets[2]))
	for _, family := range families {
		for _, number := range []byte{unix.IPPROTO_TCP, unix.IPPROTO_UDP} {
			toLAN = append(toLAN, drop(family.version, protocol(number), dnsPort, family.to))
		}
	}
	withinLAN = append(withinLAN, toLAN...)
	for _, family := range families {
		toLAN = append(toLAN, accept(family.version, family.to))
		withinLAN = append(withinLAN, accept(family.version, family.from, family.to))
	}
	return toLAN, withinLAN
}

// intervals writes prefixes as the kernel wants them: where each range begins and where it no longer goes on.
func intervals(prefixes []netip.Prefix) ([]nftables.SetElement, error) {
	var builder netipx.IPSetBuilder
	for _, prefix := range prefixes {
		builder.AddPrefix(prefix)
	}
	addresses, err := builder.IPSet()
	if err != nil {
		return nil, err
	}
	var elements []nftables.SetElement
	for _, ipRange := range addresses.Ranges() {
		elements = append(elements, nftables.SetElement{Key: ipRange.From().AsSlice()})
		// After the very last address nothing follows, and the range stays open.
		if after := ipRange.To().Next(); after.IsValid() {
			elements = append(elements, nftables.SetElement{Key: after.AsSlice(), IntervalEnd: true})
		}
	}
	return elements, nil
}

func join(parts ...statement) statement {
	var whole statement
	for _, part := range parts {
		whole = append(whole, part...)
	}
	return whole
}

func accept(when ...statement) statement {
	return append(join(when...), &expr.Verdict{Kind: expr.VerdictAccept})
}

func drop(when ...statement) statement {
	return append(join(when...), &expr.Verdict{Kind: expr.VerdictDrop})
}

// Every comparison loads something into register 1 and then looks at it.

func equals(data ...byte) statement {
	return statement{&expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: data}}
}

func in(set nftSet) statement {
	return statement{&expr.Lookup{SourceRegister: 1, SetName: set.Name, SetID: set.ID}}
}

func meta(key expr.MetaKey, data []byte) statement {
	return join(statement{&expr.Meta{Key: key, Register: 1}}, equals(data...))
}

func payload(base expr.PayloadBase, offset, length uint32) statement {
	return statement{&expr.Payload{OperationType: expr.PayloadLoad, DestRegister: 1, Base: base, Offset: offset, Len: length}}
}

func ipVersion(number byte) statement { return meta(expr.MetaKeyNFPROTO, []byte{number}) }

func protocol(number byte) statement { return meta(expr.MetaKeyL4PROTO, []byte{number}) }

func sourcePort(port uint16) statement { return portAt(0, port) }

func destinationPort(port uint16) statement { return portAt(2, port) }

func portAt(offset uint32, port uint16) statement {
	return join(payload(expr.PayloadBaseTransportHeader, offset, 2), equals(binaryutil.BigEndian.PutUint16(port)...))
}

func addressIn(offset, length uint32, set nftSet) statement {
	return join(payload(expr.PayloadBaseNetworkHeader, offset, length), in(set))
}

func interfaceIs(key expr.MetaKey, name string) statement {
	whole := make([]byte, unix.IFNAMSIZ)
	copy(whole, name)
	return meta(key, whole)
}

// interfaceBegins compares as many bytes as the name has, without the zero after it.
func interfaceBegins(key expr.MetaKey, name string) statement { return meta(key, []byte(name)) }

// connectionLabel is the highest of the 128 bits that a connection has for labels.
func connectionLabel() []byte {
	label := make([]byte, 16)
	label[15] = 1 << 7
	return label
}

func connectionLabelled() statement {
	nothing := make([]byte, 16)
	return statement{
		&expr.Ct{Key: expr.CtKeyLABELS, Register: 1},
		&expr.Bitwise{SourceRegister: 1, DestRegister: 1, Len: 16, Mask: connectionLabel(), Xor: nothing},
		&expr.Cmp{Op: expr.CmpOpNeq, Register: 1, Data: nothing},
	}
}

func labelConnection() statement {
	return statement{
		&expr.Immediate{Register: 1, Data: connectionLabel()},
		&expr.Ct{Key: expr.CtKeyLABELS, Register: 1, SourceRegister: true},
	}
}
