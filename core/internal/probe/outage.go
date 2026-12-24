// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"sync"
	"time"

	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
)

// noticeDelay is how much later than a test the monitor may learn that the interface is gone.
const noticeDelay = time.Second

// Outage remembers when this device had no default interface, or changed to another one. A test that failed at such a
// time says nothing about its exit.
type Outage struct {
	mu    sync.Mutex
	last  *control.Interface
	spans []span
}

// span has no end while it lasts.
type span struct{ from, to time.Time }

// WatchOutage follows the monitor until the returned function is called. Without a monitor nothing is remembered, and
// every failure counts.
func WatchOutage(monitor tun.DefaultInterfaceMonitor) (*Outage, func()) {
	outage := new(Outage)
	if monitor == nil {
		return outage, func() {}
	}
	callback := monitor.RegisterCallback(func(current *control.Interface, _ int) {
		outage.note(current, time.Now())
	})
	outage.note(monitor.DefaultInterface(), time.Now())
	return outage, func() { monitor.UnregisterCallback(callback) }
}

func (o *Outage) note(current *control.Interface, at time.Time) {
	o.mu.Lock()
	defer o.mu.Unlock()
	last := o.last
	o.last = current
	if n := len(o.spans); n > 0 && o.spans[n-1].to.IsZero() {
		if current != nil {
			o.spans[n-1].to = at
		}
		return
	}
	switch {
	case current == nil:
		o.spans = append(o.spans, span{from: at})
	case last != nil && (last.Index != current.Index || last.Name != current.Name):
		o.spans = append(o.spans, span{at, at})
	}
}

// Overlaps reports whether something of that kind happened during a test.
func (o *Outage) Overlaps(started, finished time.Time) bool {
	o.mu.Lock()
	defer o.mu.Unlock()
	for _, span := range o.spans {
		if finished.Before(span.from.Add(-noticeDelay)) {
			continue
		}
		if span.to.IsZero() || !started.After(span.to) {
			return true
		}
	}
	return false
}
