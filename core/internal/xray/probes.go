// FenOsa · 2026-12-26 · GPL-3.0

package xray

import (
	"context"
	"iter"
	"time"

	"github.com/xtls/xray-core/app/observatory"
	"github.com/xtls/xray-core/app/observatory/burst"
	"github.com/xtls/xray-core/common/serial"
	"github.com/xtls/xray-core/core"
)

// observationTime is enough for a server that is worth having: a handshake and a request take three or four trips there and back.
const observationTime = 1500 * time.Millisecond

// Probes are the instances of one test, one per config.
type Probes struct {
	configs   []string
	prepare   Prepare
	instances []*core.Instance // nil for a config that did not start
	asleep    []bool           // the config has an observatory, and it does nothing
}

// StartProbes starts one probe per config. errs has the reason for every config that did not start. With quiet the
// observatories stay asleep, and balancers take what they take before anything is known.
func StartProbes(configs []string, prepare func(*core.Instance) error, quiet bool) (probes *Probes, errs []error) {
	probes = &Probes{configs, prepare, make([]*core.Instance, len(configs)), make([]bool, len(configs))}
	errs = make([]error, len(configs))
	startAll(len(configs), func(i int) bool {
		parsed, err := parse(configs[i])
		if err == nil {
			probes.asleep[i] = quiet && sendToSleep(parsed)
			probes.instances[i], err = startProbe(parsed, prepare)
		}
		errs[i] = err
		return true
	})
	return probes, errs
}

func (p *Probes) Close() {
	for _, instance := range p.instances {
		if instance != nil {
			_ = instance.Close()
		}
	}
}

// Asleep goes through the configs whose observatory sleeps.
func (p *Probes) Asleep() iter.Seq2[int, string] {
	return func(yield func(int, string) bool) {
		for i, config := range p.configs {
			if p.asleep[i] && p.instances[i] != nil && !yield(i, config) {
				return
			}
		}
	}
}

// Wake puts an instance with a working observatory in the place of the one with a sleeping one, and gives it time to ask around. Different ones
// may be woken at the same time. What it has found shows only in where its balancer leads: Xray writes its list without a lock for readers.
func (p *Probes) Wake(ctx context.Context, i int) bool {
	_ = p.instances[i].Close() // it has the ports
	p.instances[i], p.asleep[i] = nil, false
	instance, err := StartProbe(p.configs[i], p.prepare)
	if err != nil {
		return false
	}
	p.instances[i] = instance
	select {
	case <-ctx.Done():
		return false
	case <-time.After(observationTime):
		return true
	}
}

// sendToSleep leaves the observatories of a config without anything to observe. They have to stay, or its balancers would not start.
func sendToSleep(config *core.Config) (found bool) {
	for i, app := range config.App {
		settings, err := app.GetInstance()
		if err != nil {
			continue
		}
		switch settings := settings.(type) {
		case *observatory.Config:
			settings.SubjectSelector = nil
			config.App[i], found = serial.ToTypedMessage(settings), true
		case *burst.Config:
			settings.SubjectSelector = nil
			config.App[i], found = serial.ToTypedMessage(settings), true
		}
	}
	return found
}
