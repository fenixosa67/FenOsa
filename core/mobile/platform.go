// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"context"
	"encoding/json"
	"errors"
	"net"
	"net/netip"
	"os"
	"slices"
	"strings"
	"sync"
	"time"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/logger"
	linked "github.com/sagernet/sing/common/x/list"
)

// Platform is what the engine asks of Android. The app implements it.
type Platform interface {
	// OpenTun makes the tunnel from the JSON of tunnelOptions and returns its file, which then belongs to the engine.
	OpenTun(options string) (int32, error)
	// Protect keeps a connection of the engine out of the tunnel.
	Protect(file int32) bool
	// OwnerOf returns the number of the app that has the connection, or -1.
	OwnerOf(protocol int32, source string, sourcePort int32, destination string, destinationPort int32) int32
	// PackagesOf returns the names of the packages that share the number, with commas.
	PackagesOf(owner int32) string
	// Interfaces returns the JSON of a list of networkInterface.
	Interfaces() string
	// WatchNetwork asks for calls of Engine.NetworkChanged, the first one at once. A test of servers never calls it.
	WatchNetwork(on bool)
	// Lookup asks the DNS of the current network, past the tunnel. family is 4 or 6; the answer has commas.
	Lookup(family int32, host string) (string, error)
}

// tunnelOptions is what the app needs to know to open the tunnel.
type tunnelOptions struct {
	MTU       int      `json:"mtu"`
	Addresses []string `json:"addresses"`
	Routes    []string `json:"routes"`
	DNS       []string `json:"dns"`
	Include   []string `json:"include"`
	Exclude   []string `json:"exclude"`
}

type networkInterface struct {
	Index     int      `json:"index"`
	MTU       int      `json:"mtu"`
	Name      string   `json:"name"`
	Addresses []string `json:"addresses"`
	Flags     uint32   `json:"flags"` // of Linux
	Kind      string   `json:"kind"`  // wifi, cellular, ethernet, other
	DNS       []string `json:"dns"`
	Metered   bool     `json:"metered"`
}

var kinds = map[string]C.InterfaceType{
	"wifi": C.InterfaceTypeWIFI, "cellular": C.InterfaceTypeCellular, "ethernet": C.InterfaceTypeEthernet, "other": C.InterfaceTypeOther,
}

// phone shows Android to sing-box.
type phone struct {
	platform Platform
	networks adapter.NetworkManager
	monitor  *monitor

	mu        sync.Mutex
	addresses []netip.Addr // of the tunnel
}

var _ adapter.PlatformInterface = (*phone)(nil)

func (p *phone) Initialize(networks adapter.NetworkManager) error {
	p.networks = networks
	return nil
}

func (p *phone) UsePlatformAutoDetectInterfaceControl() bool { return true }

func (p *phone) AutoDetectInterfaceControl(file int) error {
	if !p.platform.Protect(int32(file)) {
		return errors.New("the connection could not be kept out of the tunnel")
	}
	return nil
}

func (p *phone) UsePlatformInterface() bool { return true }

func texts[T interface{ String() string }](values []T) []string {
	result := make([]string, 0, len(values))
	for _, value := range values {
		result = append(result, value.String())
	}
	return result
}

func (p *phone) OpenInterface(options *tun.Options, _ option.TunPlatformOptions) (tun.Tun, error) {
	routes, err := options.BuildAutoRouteRanges(true)
	if err != nil {
		return nil, err
	}
	servers, err := options.DNSServerAddress()
	if err != nil {
		return nil, err
	}
	// The address for DNS is one of a home network. With those kept out of the tunnel, it needs a way of its own.
	for _, server := range servers {
		if !slices.ContainsFunc(routes, func(route netip.Prefix) bool { return route.Contains(server) }) {
			routes = append(routes, netip.PrefixFrom(server, server.BitLen()))
		}
	}
	prefixes := append(append([]netip.Prefix{}, options.Inet4Address...), options.Inet6Address...)
	file, err := p.platform.OpenTun(string(mustJSON(tunnelOptions{
		MTU: int(options.MTU), Addresses: texts(prefixes), Routes: texts(routes), DNS: texts(servers),
		Include: options.IncludePackage, Exclude: options.ExcludePackage,
	})))
	if err != nil {
		return nil, err
	}
	options.Name, err = tunnelName(int(file))
	if err != nil {
		closeFile(int(file))
		return nil, E.Cause(err, "query the name of the tunnel")
	}
	options.InterfaceMonitor.RegisterMyInterface(options.Name)
	options.FileDescriptor = int(file)
	p.mu.Lock()
	p.addresses = nil
	for _, prefix := range prefixes {
		p.addresses = append(p.addresses, prefix.Addr())
	}
	p.mu.Unlock()
	return tun.New(*options)
}

func (p *phone) MyInterfaceAddress() []netip.Addr {
	p.mu.Lock()
	defer p.mu.Unlock()
	return p.addresses
}

func (p *phone) ProcessPlatformOptions(option.TunPlatformOptions) error { return nil }

func (p *phone) UsePlatformDefaultInterfaceMonitor() bool { return true }

func (p *phone) CreateDefaultInterfaceMonitor(logger logger.Logger) tun.DefaultInterfaceMonitor {
	p.monitor = &monitor{phone: p, logger: logger}
	return p.monitor
}

func (p *phone) UsePlatformNetworkInterfaces() bool { return true }

func (p *phone) NetworkInterfaces() ([]adapter.NetworkInterface, error) {
	var found []networkInterface
	if err := json.Unmarshal([]byte(p.platform.Interfaces()), &found); err != nil {
		return nil, err
	}
	if len(found) == 0 { // there is always one, so better go on with what is known
		return nil, errors.New("the phone names no networks")
	}
	interfaces := make([]adapter.NetworkInterface, 0, len(found))
	seen := make(map[string]bool)
	for _, item := range found {
		if seen[item.Name] {
			continue
		}
		seen[item.Name] = true
		var addresses []netip.Prefix
		for _, address := range item.Addresses {
			if prefix, err := netip.ParsePrefix(address); err == nil {
				addresses = append(addresses, prefix)
			}
		}
		interfaces = append(interfaces, adapter.NetworkInterface{
			Interface:  control.Interface{Index: item.Index, MTU: item.MTU, Name: item.Name, Addresses: addresses, Flags: linkFlags(item.Flags)},
			Type:       kinds[item.Kind],
			DNSServers: item.DNS,
			Expensive:  item.Metered,
		})
	}
	return interfaces, nil
}

// linkFlags turns the flags of Linux into those of the package net.
func linkFlags(raw uint32) net.Flags {
	var flags net.Flags
	for _, pair := range []struct {
		raw  uint32
		flag net.Flags
	}{{0x1, net.FlagUp}, {0x2, net.FlagBroadcast}, {0x8, net.FlagLoopback}, {0x10, net.FlagPointToPoint}, {0x40, net.FlagRunning}, {0x1000, net.FlagMulticast}} {
		if raw&pair.raw != 0 {
			flags |= pair.flag
		}
	}
	return flags
}

func (p *phone) UnderNetworkExtension() bool              { return false }
func (p *phone) UnderAppStore() bool                      { return false }
func (p *phone) NetworkExtensionIncludeAllNetworks() bool { return false }
func (p *phone) ClearDNSCache()                           {}
func (p *phone) RequestPermissionForWIFIState() error     { return nil }
func (p *phone) UsePlatformWIFIMonitor() bool             { return true }
func (p *phone) ReadWIFIState(context.Context) adapter.WIFIState {
	return adapter.WIFIState{}
}

func (p *phone) UsePlatformConnectionOwnerFinder() bool { return true }

func (p *phone) FindConnectionOwner(request *adapter.FindConnectionOwnerRequest) (*adapter.ConnectionOwner, error) {
	owner := p.platform.OwnerOf(request.IpProtocol, request.SourceAddress, request.SourcePort, request.DestinationAddress, request.DestinationPort)
	if owner < 0 {
		return nil, errors.New("the app is not known")
	}
	return &adapter.ConnectionOwner{UserId: owner, PackageNames: list(p.platform.PackagesOf(owner))}, nil
}

func (p *phone) UsePlatformNotification() bool                             { return true }
func (p *phone) SendNotification(*adapter.Notification) error              { return nil }
func (p *phone) CancelNotification(string, int32) error                    { return nil }
func (p *phone) UsePlatformNeighborResolver() bool                         { return false }
func (p *phone) StartNeighborMonitor(adapter.NeighborUpdateListener) error { return os.ErrInvalid }
func (p *phone) CloseNeighborMonitor(adapter.NeighborUpdateListener) error { return nil }
func (p *phone) UsePlatformShell() bool                                    { return false }
func (p *phone) CheckPlatformShell() error                                 { return os.ErrInvalid }
func (p *phone) LookupUser(string) (*adapter.PlatformUser, error)          { return nil, os.ErrInvalid }
func (p *phone) LookupSFTPServer() (string, error)                         { return "", os.ErrInvalid }
func (p *phone) ReadSystemSSHHostKey() ([]byte, error)                     { return nil, os.ErrInvalid }
func (p *phone) TailscaleHostname() string                                 { return "" }
func (p *phone) UsePlatformBridge() bool                                   { return false }
func (p *phone) CreateBridge(adapter.BridgeOptions) (adapter.BridgeSession, error) {
	return nil, os.ErrInvalid
}
func (p *phone) UsePlatformAutoRedirect() bool { return false }

func (p *phone) OpenShellSession(*adapter.PlatformUser, string, []string, string, int32, int32) (adapter.ShellSession, error) {
	return nil, os.ErrInvalid
}

func (p *phone) CreateAutoRedirect(adapter.AutoRedirectOptions) (adapter.AutoRedirectSession, error) {
	return nil, os.ErrInvalid
}

// monitor tells sing-box which network the phone uses. Android says so to the app, and the app to us.
type monitor struct {
	phone  *phone
	logger logger.Logger

	mu        sync.Mutex
	current   *control.Interface
	known     bool
	callbacks linked.List[tun.DefaultInterfaceUpdateCallback]
	mine      []string
}

func (m *monitor) Start() error {
	m.phone.platform.WatchNetwork(true)
	return nil
}

func (m *monitor) Close() error {
	m.phone.platform.WatchNetwork(false)
	return nil
}

func (m *monitor) DefaultInterface() *control.Interface {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.current
}

func (m *monitor) OverrideAndroidVPN() bool { return false }
func (m *monitor) AndroidVPNEnabled() bool  { return false }

func (m *monitor) RegisterCallback(callback tun.DefaultInterfaceUpdateCallback) *linked.Element[tun.DefaultInterfaceUpdateCallback] {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.callbacks.PushBack(callback)
}

func (m *monitor) UnregisterCallback(element *linked.Element[tun.DefaultInterfaceUpdateCallback]) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.callbacks.Remove(element)
}

func (m *monitor) RegisterMyInterface(name string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.mine = append(m.mine, name)
}

func (m *monitor) MyInterfaces() []string {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.mine
}

// changed takes the number of the new network, or -1 when there is none.
func (m *monitor) changed(index int) {
	var next *control.Interface
	for attempt := 1; ; attempt++ {
		err := m.phone.networks.UpdateInterfaces()
		if err == nil && index >= 0 {
			next, err = m.phone.networks.InterfaceFinder().ByIndex(index)
		}
		if err == nil {
			break
		}
		if attempt < 5 { // Android may be taking away the old tunnel in this very moment, and there will be no other call
			time.Sleep(50 * time.Millisecond)
			continue
		}
		m.logger.Error(E.Cause(err, "find the network"))
		if index >= 0 {
			return
		}
		break
	}
	m.mu.Lock()
	same := m.known && next != nil && m.current != nil && next.Name == m.current.Name && next.Index == m.current.Index
	m.current, m.known = next, true
	callbacks := m.callbacks.Array()
	m.mu.Unlock()
	if same {
		return
	}
	for _, callback := range callbacks {
		callback(next, 0)
	}
}

// addressesIn reads the answer of Platform.Lookup.
func addressesIn(text string) []netip.Addr {
	var addresses []netip.Addr
	for _, item := range strings.Split(text, ",") {
		if address, err := netip.ParseAddr(strings.TrimSpace(item)); err == nil {
			addresses = append(addresses, address.WithZone("").Unmap())
		}
	}
	return addresses
}
