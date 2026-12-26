// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"log"

	"FenOsaCore/gen"
	"FenOsaCore/internal/boxmain"
	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/testenv"

	"github.com/sagernet/sing-box/option"
)

// boxRequest is what each question for a test says about the box to test with.
type boxRequest interface {
	GetConfig() string
	GetNeedXray() bool
	GetXrayConfig() string
	GetXrayFullConfigs() []string
	GetXrayOutboundDnsStrategy() string
	GetOutboundTags() []string
	GetUseDefaultOutbound() bool
}

// testBox is a box to test with; the caller has to close it. With live it is the running one, which closing leaves
// alone, and otherwise one that is made for this test.
// With quiet the observatories of the users' configs sleep until env.Observe.
func (c *core) testBox(in boxRequest, live, quiet bool) (*testenv.Env[*boxmain.Box], error) {
	if live {
		running := c.box.Load()
		if running == nil {
			return nil, errNotRunning
		}
		return testenv.Current(running.Box, in.GetOutboundTags(), in.GetUseDefaultOutbound()), nil
	}
	request := testenv.Request{
		NeedXray:           in.GetNeedXray(),
		XrayConfig:         in.GetXrayConfig(),
		XrayFullConfigs:    in.GetXrayFullConfigs(),
		XrayDNSStrategy:    in.GetXrayOutboundDnsStrategy(),
		Tags:               in.GetOutboundTags(),
		UseDefaultOutbound: in.GetUseDefaultOutbound(),
		QuietObservers:     quiet,
	}
	return testenv.Prepare(request, c.egress, func(created func(context.Context)) (*boxmain.Box, func(), error) {
		var routes probe.XrayProbeRoutes
		box, cancel, err := boxmain.Create([]byte(in.GetConfig()), created, func(options *option.Options) {
			setMark(options, c.redirectMark.Load())
			probe.LimitWireGuardWorkers(options)
			routes = probe.CollectXrayProbeRoutes(options, in.GetXrayConfig(), in.GetXrayFullConfigs())
		})
		if err != nil {
			return nil, nil, err
		}
		routes.Register(box.Context())
		return box, func() { box.CloseWithTimeout(cancel, closeLimit, log.Println, false) }, nil
	})
}

// tunnelsOfFailed explains failed tests: the state of each tunnel in tags whose test failed. The test has already
// waited for the tunnel, so this does not wait. It has to come before the box is closed.
func tunnelsOfFailed(ctx context.Context, box *boxmain.Box, tags []string, failed map[string]bool) []*gen.VPNEndpointStatus {
	var unknown []string
	for _, tag := range tags {
		if failed[tag] {
			unknown = append(unknown, tag)
		}
	}
	if len(unknown) == 0 {
		return nil
	}
	return tunnels(ctx, box.Context(), unknown, 0)
}
