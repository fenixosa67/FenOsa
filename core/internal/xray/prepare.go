// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"context"
	"sync/atomic"

	"FenOsaCore/internal/xraydns"

	"github.com/xtls/xray-core/core"
	"github.com/xtls/xray-core/transport/internet"
)

// BoxContext holds the context of the box that an Xray instance belongs to. The box is created after the instance, so
// the context comes later. Every box needs its own: a box for tests must not answer for the running one.
type BoxContext struct {
	published atomic.Pointer[context.Context]
}

func (b *BoxContext) Publish(ctx context.Context) {
	b.published.Store(&ctx)
}

// Get returns nil until a context is published.
func (b *BoxContext) Get() context.Context {
	if ctx := b.published.Load(); ctx != nil {
		return *ctx
	}
	return nil
}

// Preparer keeps an instance out of an active Tun: its connections leave through the interface that egress names (nil
// leaves the choice to the system), and the box's direct DNS looks up its servers.
func Preparer(egress func() (string, uint32), dnsStrategy string, boxCtx xraydns.BoxProvider) func(*core.Instance) error {
	return func(instance *core.Instance) error {
		if egress != nil {
			instance.SetEgress(egress())
		}
		if dnsStrategy != "" && boxCtx != nil {
			// The client remembers the DNS transport of its box, so instances do not share one.
			instance.SetOutboundDNS(xraydns.New(boxCtx), internet.ParseDomainStrategy(dnsStrategy))
		}
		return nil
	}
}
