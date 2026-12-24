// FenOsa · 2026-12-23 · GPL-3.0

// Package xray runs Xray instances beside the box: resident ones, ones that a gate starts on demand, and short-lived
// ones for tests.
package xray

import (
	"context"
	"strings"

	"github.com/xtls/xray-core/core"
	"github.com/xtls/xray-core/infra/conf/serial"
)

// Prepare finishes a new instance before it starts.
type Prepare = func(*core.Instance) error

func parse(config string) (*core.Config, error) {
	decoded, err := serial.DecodeJSONConfig(strings.NewReader(config))
	if err != nil {
		return nil, err
	}
	return decoded.Build()
}

// CheckXrayConfig says what is wrong with a config. It creates no instance, so many checks may run beside a live one.
func CheckXrayConfig(config string) error {
	_, err := parse(config)
	return err
}

// create makes an instance that has not started yet.
func create(config string, prepare Prepare) (*core.Instance, error) {
	parsed, err := parse(config)
	if err != nil {
		return nil, err
	}
	instance, err := core.New(parsed)
	if err != nil {
		return nil, err
	}
	return prepared(instance, prepare)
}

// StartProbe starts an instance for a test: closing it also ends the connections that it is still opening.
func StartProbe(config string, prepare func(*core.Instance) error) (*core.Instance, error) {
	parsed, err := parse(config)
	if err != nil {
		return nil, err
	}
	ctx, end := context.WithCancel(context.Background())
	instance, err := core.NewProbe(ctx, parsed)
	if err != nil {
		end()
		return nil, err
	}
	if err = instance.AddFeature(&lifetime{end}); err != nil {
		end()
		_ = instance.Close()
		return nil, err
	}
	if instance, err = prepared(instance, prepare); err != nil {
		return nil, err
	}
	return started(instance)
}

// StartProbes starts one probe per config. errs has the reason for every config that did not start; the caller closes
// the instances that did.
func StartProbes(configs []string, prepare func(*core.Instance) error) (instances []*core.Instance, errs []error) {
	instances, errs = make([]*core.Instance, 0, len(configs)), make([]error, len(configs))
	for i, config := range configs {
		var instance *core.Instance
		if instance, errs[i] = StartProbe(config, prepare); errs[i] == nil {
			instances = append(instances, instance)
		}
	}
	return instances, errs
}

func CloseInstances(instances []*core.Instance) {
	for _, instance := range instances {
		_ = instance.Close()
	}
}

// prepared and started close an instance that fails them.
func prepared(instance *core.Instance, prepare Prepare) (*core.Instance, error) {
	if prepare == nil {
		return instance, nil
	}
	if err := prepare(instance); err != nil {
		_ = instance.Close()
		return nil, err
	}
	return instance, nil
}

func started(instance *core.Instance) (*core.Instance, error) {
	if err := instance.Start(); err != nil {
		_ = instance.Close()
		return nil, err
	}
	return instance, nil
}

// lifetime is a feature of a probe. Xray closes the features with the instance, and that ends the probe's context.
type lifetime struct{ end context.CancelFunc }

func (*lifetime) Type() any    { return (*lifetime)(nil) }
func (*lifetime) Start() error { return nil }

func (l *lifetime) Close() error {
	l.end()
	return nil
}

// resident is an instance that runs as long as its stack.
type resident struct {
	config   string
	prepare  Prepare
	instance *core.Instance // nil after a restart that failed
}

func newResident(config string, prepare Prepare) (*resident, error) {
	instance, err := create(config, prepare)
	if err != nil {
		return nil, err
	}
	if instance, err = started(instance); err != nil {
		return nil, err
	}
	return &resident{config, prepare, instance}, nil
}

// restart puts a fresh instance in the place of the running one. Where listeners can share a port, the old one serves
// until the new one is up, so that no connection meets a closed port and a failed start changes nothing. Elsewhere the
// old one has to free its ports first.
func (r *resident) restart() error {
	next, err := create(r.config, r.prepare)
	if err != nil {
		return err
	}
	if !listenersSharePorts {
		r.close()
	}
	if next, err = started(next); err != nil {
		return err
	}
	r.close()
	r.instance = next
	return nil
}

func (r *resident) close() {
	if r.instance != nil {
		_ = r.instance.Close()
		r.instance = nil
	}
}
