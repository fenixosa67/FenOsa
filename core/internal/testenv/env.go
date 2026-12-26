// FenOsa · 2026-12-23 · GPL-3.0

// Package testenv builds what a batch of tests runs against: either the box that is connected now, or a box made for
// the batch together with the Xray instances that it dials through.
package testenv

import (
	"context"
	"net/netip"
	"slices"
	"sync"

	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/xray"

	"github.com/xtls/xray-core/core"
)

// Env is a started box and the tags to test in it.
type Env[B probe.Box] struct {
	Box  B
	Tags []string

	closeBox func() // nil for a box that belongs to somebody else
	xray     instances
}

// Close stops the instances before the box, because they look names up through it.
func (e *Env[B]) Close() {
	e.xray.close()
	if e.closeBox != nil {
		e.closeBox()
	}
}

// Current is the running box. It is tested as a whole, through "proxy" if there is such an outbound and through the
// default one otherwise; which tags the window asked about makes no difference.
func Current[B probe.Box](box B, _ []string, useDefaultOutbound bool) *Env[B] {
	const selected = "proxy"
	if _, exists := box.Outbound().Outbound(selected); exists && !useDefaultOutbound {
		return &Env[B]{Box: box, Tags: []string{selected}}
	}
	return &Env[B]{Box: box, Tags: defaultTag(box)}
}

func defaultTag(box probe.Box) []string {
	return []string{box.Outbound().Default().Tag()}
}

// Request describes the environment of one batch.
type Request struct {
	NeedXray           bool   // start XrayConfig, which the window generated for all tags together
	XrayConfig         string // must start, or there is no environment
	XrayFullConfigs    []string
	XrayDNSStrategy    string
	Tags               []string
	UseDefaultOutbound bool // test the default outbound instead of Tags
	QuietObservers     bool // leave the observatories in XrayFullConfigs asleep until Observe
}

// Prepare starts the Xray instances and then the box. The instances look names up through the box, so build has to
// publish the context of its box after creating it and before starting it. If a complete config of the user does not
// start, only the tags that lead to it fail.
func Prepare[B probe.Box](request Request, egress func() (string, uint32),
	build func(publish func(context.Context)) (B, func(), error)) (*Env[B], error) {
	env := &Env[B]{Tags: request.Tags}
	ready := false
	defer func() {
		if !ready {
			env.Close()
		}
	}()

	var boxCtx xray.BoxContext
	failed, err := env.xray.start(request, xray.Preparer(egress, request.XrayDNSStrategy, boxCtx.Get))
	if err != nil {
		return nil, err
	}
	if env.Box, env.closeBox, err = build(boxCtx.Publish); err != nil {
		env.closeBox = nil
		return nil, err
	}
	if request.UseDefaultOutbound {
		env.Tags = defaultTag(env.Box)
	}
	if len(failed) > 0 {
		failures, err := probe.MapXrayFailures(env.Box, env.Tags, failed)
		if err != nil {
			return nil, err
		}
		failures.Register(env.Box.Context())
	}
	ready = true
	return env, nil
}

// observersAtOnce is how many configs Observe wakes together. One may have dozens of servers and asks all of them.
const observersAtOnce = 5

// Observe wakes the observatories behind these tags and returns the tags that are worth another test now: those with a
// balancer that knows by now which of its servers work. Asleep, a balancer takes its fallback, and that alone may be dead.
func (e *Env[B]) Observe(ctx context.Context, tags []string) []string {
	bridges := probe.FullConfigsBehind(e.Box, tags)
	wanted := make(map[netip.AddrPort]bool)
	for _, behind := range bridges {
		for _, bridge := range behind {
			wanted[bridge] = true
		}
	}
	found := e.xray.observe(ctx, wanted)
	return slices.DeleteFunc(slices.Clone(tags), func(tag string) bool {
		return !slices.ContainsFunc(bridges[tag], func(bridge netip.AddrPort) bool { return found[bridge] })
	})
}

// instances are the Xray instances of one environment.
type instances struct {
	generated *core.Instance
	complete  *xray.Probes
}

// observe tells behind which of the bridges an observatory has looked around.
func (i *instances) observe(ctx context.Context, bridges map[netip.AddrPort]bool) map[netip.AddrPort]bool {
	found := make(map[netip.AddrPort]bool)
	if i.complete == nil || len(bridges) == 0 {
		return found
	}
	var mu sync.Mutex
	var wait sync.WaitGroup
	slots := make(chan struct{}, observersAtOnce)
	for n, config := range i.complete.Asleep() {
		bridge, ok := probe.FullConfigBridge(config)
		if !ok || !bridges[bridge] {
			continue
		}
		slots <- struct{}{}
		wait.Go(func() {
			defer func() { <-slots }()
			if i.complete.Wake(ctx, n) {
				mu.Lock()
				defer mu.Unlock()
				found[bridge] = true
			}
		})
	}
	wait.Wait()
	return found
}

// start returns the bridges in front of the complete configs that did not start, with the reasons. The caller closes
// what has started, also after an error.
func (i *instances) start(request Request, prepare xray.Prepare) (failed map[netip.AddrPort]error, err error) {
	if request.NeedXray {
		if i.generated, err = xray.StartProbe(request.XrayConfig, prepare); err != nil {
			return nil, err
		}
	}
	var reasons []error
	i.complete, reasons = xray.StartProbes(request.XrayFullConfigs, prepare, request.QuietObservers)
	failed = make(map[netip.AddrPort]error)
	for n, reason := range reasons {
		if reason == nil {
			continue
		}
		bridge, found := probe.FullConfigBridge(request.XrayFullConfigs[n])
		if !found {
			return nil, reason
		}
		failed[bridge] = reason
	}
	return failed, nil
}

func (i *instances) close() {
	if i.complete != nil {
		i.complete.Close()
	}
	if i.generated != nil {
		_ = i.generated.Close()
	}
}
