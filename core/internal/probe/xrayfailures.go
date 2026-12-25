// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"net/netip"

	"github.com/sagernet/sing/service"
)

// XrayFailures says of a tag why the Xray config that it leads to did not start.
type XrayFailures map[string]error

// Register makes the failures known to the tests of a box.
func (f XrayFailures) Register(ctx context.Context) {
	if len(f) > 0 {
		service.MustRegister(ctx, f)
	}
}

// FullConfigBridge returns the address of the bridge in front of a complete Xray config.
func FullConfigBridge(xrayConfig string) (netip.AddrPort, bool) {
	for _, bridge := range bridgesOf(xrayConfig, true) {
		if bridge.route.fullConfig.IsValid() {
			return bridge.address, true
		}
	}
	return netip.AddrPort{}, false
}

// MapXrayFailures finds the tags that lead to a bridge whose config did not start. The box must know the routes from
// CollectXrayProbeRoutes. If no tag leads to one of the bridges, its error is returned: nobody would see it otherwise.
func MapXrayFailures(box Box, tags []string, failed map[netip.AddrPort]error) (XrayFailures, error) {
	routes := service.FromContext[XrayProbeRoutes](box.Context())
	failures := make(XrayFailures)
	used := make(map[netip.AddrPort]bool)
	for _, tag := range tags {
		for hop := range chain(box, tag) {
			address := routes[hop].fullConfig
			err, ok := failed[address]
			if !ok {
				continue
			}
			used[address] = true
			if failures[tag] == nil {
				failures[tag] = err
			}
		}
	}
	for address, err := range failed {
		if !used[address] {
			return nil, err
		}
	}
	return failures, nil
}
