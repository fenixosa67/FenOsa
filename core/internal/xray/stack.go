// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"context"
	"fmt"
	"log"
	"runtime"
	"sync"
	"time"

	"github.com/xtls/xray-core/core"
)

type StackOptions struct {
	NeedXray bool
	Config   string
	// Lazy puts Config behind a gate; its instance ends after Idle without connections, or never if Idle is 0.
	Lazy bool
	Idle time.Duration
	// FullConfigs are whole configs of the user. Each has a gate of its own, with FullIdle.
	FullConfigs []string
	FullIdle    time.Duration
	DNSStrategy string
	Egress      func() (string, uint32)
}

// Stack is all that runs of Xray beside one box. The methods work on a nil Stack too, which has nothing.
type Stack struct {
	box BoxContext

	mu         sync.Mutex
	closed     bool
	recycledAt time.Time
	resident   *resident
	gates      []*Gate // that of Config, if it is lazy, then those of the full configs
}

// Start starts everything or, after an error, nothing. Instances shows each part as soon as it is up.
func (s *Stack) Start(options StackOptions) error {
	err := s.start(options)
	if err != nil {
		s.Close()
	}
	return err
}

func (s *Stack) start(options StackOptions) error {
	prepare := Preparer(options.Egress, options.DNSStrategy, s.box.Get)
	switch {
	case options.NeedXray && options.Lazy:
		gate, err := newGate(options.Config, options.Idle, prepare)
		if err != nil {
			return err
		}
		s.adopt(nil, gate)
	case options.NeedXray:
		resident, err := newResident(options.Config, prepare)
		if err != nil {
			return err
		}
		s.adopt(resident)
	}
	gates, err := newGates(options.FullConfigs, options.FullIdle, prepare)
	s.adopt(nil, gates...)
	return err
}

// adopt closes the parts at once if the stack was closed while they started.
func (s *Stack) adopt(r *resident, gates ...*Gate) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		closeParts(r, gates)
		return
	}
	if r != nil {
		s.resident = r
	}
	s.gates = append(s.gates, gates...)
}

// newGates returns the gates that it could open, and the first error in the order of the configs.
func newGates(configs []string, idle time.Duration, prepare Prepare) ([]*Gate, error) {
	gates, errs := make([]*Gate, len(configs)), make([]error, len(configs))
	startAll(len(configs), func(i int) bool {
		gates[i], errs[i] = newGate(configs[i], idle, prepare)
		return i > 0 || errs[i] == nil
	})

	var opened []*Gate
	for _, gate := range gates {
		if gate != nil {
			opened = append(opened, gate)
		}
	}
	return opened, firstError(errs)
}

// startAll starts many instances: the first one alone, because it loads the geo tables, which the others then find in memory. If start returns
// false for that one, it is the only one.
func startAll(count int, start func(i int) bool) {
	if count == 0 || !start(0) {
		return
	}
	var wait sync.WaitGroup
	slots := make(chan struct{}, runtime.NumCPU())
	for i := 1; i < count; i++ {
		slots <- struct{}{}
		wait.Go(func() {
			defer func() { <-slots }()
			start(i)
		})
	}
	wait.Wait()
}

func firstError(errs []error) error {
	for _, err := range errs {
		if err != nil {
			return err
		}
	}
	return nil
}

// PublishBoxContext belongs between the creation of the box and its start: during the start the box may already
// download a rule-set through Xray.
func (s *Stack) PublishBoxContext(ctx context.Context) {
	s.box.Publish(ctx)
}

// Instances returns the live ones. A gate without an instance adds none, so there may be fewer than configs.
func (s *Stack) Instances() []*core.Instance {
	if s == nil {
		return nil
	}
	s.mu.Lock()
	resident, gates := s.resident, s.gates
	var live []*core.Instance
	if resident != nil && resident.instance != nil {
		live = append(live, resident.instance)
	}
	s.mu.Unlock()
	// Without the lock: a gate that is starting its instance answers only after that.
	for _, gate := range gates {
		if instance := gate.Instance(); instance != nil {
			live = append(live, instance)
		}
	}
	return live
}

// Recycle replaces every live instance, but not again within cooldown. A gate starts the next one when it needs it;
// the resident one has nobody to hold its ports and restarts right away.
func (s *Stack) Recycle(cooldown time.Duration) {
	if s == nil {
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed || time.Since(s.recycledAt) < cooldown {
		return
	}
	for _, gate := range s.gates {
		gate.Recycle()
	}
	if s.resident != nil {
		if err := s.resident.restart(); err != nil {
			FailureLog(fmt.Sprintf("Xray: cannot restart the instance for a network reset: %v", err))
		} else {
			log.Println("Xray: restarted the instance for a network reset")
		}
	}
	s.recycledAt = time.Now()
}

// Close waits for a Recycle that is running. Instances returns nothing from then on, not even instances that are
// still closing.
func (s *Stack) Close() {
	if s == nil {
		return
	}
	s.mu.Lock()
	resident, gates := s.resident, s.gates
	s.resident, s.gates, s.closed = nil, nil, true
	s.mu.Unlock()
	closeParts(resident, gates)
}

func closeParts(r *resident, gates []*Gate) {
	for _, gate := range gates {
		gate.Close()
	}
	if r != nil {
		r.close()
	}
}
