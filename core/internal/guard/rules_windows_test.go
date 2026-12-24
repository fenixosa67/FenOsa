// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"runtime"
	"slices"
	"testing"
	"unsafe"

	"golang.org/x/sys/windows"
)

// passes tells what the rules make of a packet: on each layer the matching rule with the highest weight decides.
func passes(rules []rule, layer windows.GUID, packet map[windows.GUID]any) bool {
	verdict, best := true, -1
	for _, rule := range rules {
		if !slices.Contains(rule.layers, layer) || int(rule.weight) <= best {
			continue
		}
		fits := map[windows.GUID]bool{}
		for _, condition := range rule.when {
			fits[condition.field] = fits[condition.field] || condition.value == packet[condition.field]
		}
		matching := true
		for _, fit := range fits {
			matching = matching && fit
		}
		if matching {
			verdict, best = !rule.block, int(rule.weight)
		}
	}
	return verdict
}

func TestRulesDecide(t *testing.T) {
	program := &fwpByteBlob{size: 1}
	tun := tunAdapter{luid: 77, index: 7}
	type packet = map[windows.GUID]any
	home := lan4[2]
	dns := packet{conditionIPProtocol: protoUDP, conditionIPRemotePort: uint16(53), conditionIPRemoteAddress: home}
	tests := []struct {
		name   string
		layer  windows.GUID
		packet packet
		strict bool // without the local network
		lan    bool // with it
	}{
		{"stranger", layerALEAuthConnectV4, packet{}, false, false},
		{"stranger, IPv6", layerALEAuthConnectV6, packet{}, false, false},
		{"stranger comes in", layerALEAuthRecvAcceptV4, packet{}, false, false},
		{"stranger is forwarded", layerIPForwardV4, packet{}, false, false},
		{"stranger is forwarded, IPv6", layerIPForwardV6, packet{}, false, false},
		{"FenOsa", layerALEAuthConnectV4, packet{conditionALEAppID: program}, true, true},
		{"into the tun", layerALEAuthConnectV6, packet{conditionIPLocalInterface: tun.luid}, true, true},
		{"another adapter", layerALEAuthConnectV6, packet{conditionIPLocalInterface: uint64(78)}, false, false},
		{"hotspot into the tun", layerIPForwardV4, packet{conditionDestinationInterfaceIndex: tun.index}, true, true},
		{"loopback", layerALEAuthConnectV4, packet{conditionFlags: loopback{}}, true, true},
		{"printer", layerALEAuthConnectV4, packet{conditionIPRemoteAddress: home}, false, true},
		{"DNS of the router", layerALEAuthConnectV4, dns, false, false},
		{"API is asked", layerALEAuthRecvAcceptV4, packet{conditionIPProtocol: protoTCP, conditionIPLocalPort: uint16(9090)}, true, true},
		{"from the API's port", layerALEAuthConnectV4, packet{conditionIPProtocol: protoTCP, conditionIPLocalPort: uint16(9090)}, false, false},
		{"DHCP", layerALEAuthConnectV4, packet{conditionIPProtocol: protoUDP, conditionIPLocalPort: uint16(68),
			conditionIPRemotePort: uint16(67), conditionIPRemoteAddress: uint32(0xffffffff)}, true, true},
		{"DHCP to a far server", layerALEAuthConnectV4, packet{conditionIPProtocol: protoUDP, conditionIPLocalPort: uint16(68),
			conditionIPRemotePort: uint16(67)}, false, false},
	}
	for _, allowLAN := range []bool{false, true} {
		rules := slices.Concat(blockRules(), lastingRules(&settings{allowLAN: allowLAN, apiPort: 9090}, []*fwpByteBlob{program}), tunRules([]tunAdapter{tun}))
		for _, test := range tests {
			want := test.strict
			if allowLAN {
				want = test.lan
			}
			if got := passes(rules, test.layer, test.packet); got != want {
				t.Errorf("%s (LAN allowed: %t): passes %t", test.name, allowLAN, got)
			}
		}
	}
}

func TestNoTunNoRules(t *testing.T) {
	if rules := tunRules(nil); rules != nil {
		t.Errorf("a rule without a condition lets everything through: %v", rules)
	}
	for _, rule := range lastingRules(&settings{allowLAN: true, apiPort: 1}, []*fwpByteBlob{{}}) {
		if !rule.block && len(rule.when) == 0 {
			t.Errorf("%s lets everything through", rule.name)
		}
	}
}

func TestFilterForWindows(t *testing.T) {
	var pin runtime.Pinner
	defer pin.Unpin()
	filter := (&engine{}).filter(tunRules([]tunAdapter{{luid: 5, index: 6}})[0], layerIPForwardV4, &pin)
	if name := windows.UTF16PtrToString(filter.displayData.name); name != "FenOsa: permit tun" {
		t.Errorf("name %q", name)
	}
	if filter.layerKey != layerIPForwardV4 || filter.action.typ != fwpActionPermit || filter.weight.value != weightTun {
		t.Errorf("got %+v", filter)
	}
	conditions := unsafe.Slice(filter.filterCondition, filter.numFilterConditions)
	if len(conditions) != 1 || conditions[0].fieldKey != conditionIPLocalInterface || conditions[0].conditionValue.typ != fwpUint64 {
		t.Errorf("got %+v", conditions)
	}
}

func TestIsTun(t *testing.T) {
	tests := []struct {
		alias, name string
		want        bool
	}{
		{"fenosa-tun", "fenosa-tun", true},
		{"FenOsa-Tun", "fenosa-tun", true},
		{"fenosa-tun 2", "fenosa-tun", true},
		{"fenosa-tun x", "fenosa-tun", false},
		{"fenosa-tun2", "fenosa-tun", false},
		{"fenosa-tun ", "fenosa-tun", false},
		{"other", "fenosa-tun", false},
	}
	for _, test := range tests {
		if got := isTun(test.alias, test.name); got != test.want {
			t.Errorf("isTun(%q, %q) = %t", test.alias, test.name, got)
		}
	}
}
