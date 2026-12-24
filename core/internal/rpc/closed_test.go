// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"sync/atomic"
	"testing"
	"testing/synctest"
	"time"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/common/trafficcontrol"
)

func closedAt(at time.Time) *trafficcontrol.TrackerMetadata {
	return &trafficcontrol.TrackerMetadata{ID: uuid.Must(uuid.NewV4()), ClosedAt: at}
}

func ids(connections []*trafficcontrol.TrackerMetadata) []uuid.UUID {
	var all []uuid.UUID
	for _, connection := range connections {
		all = append(all, connection.ID)
	}
	return all
}

func TestClosedList(t *testing.T) {
	var last atomic.Uint64
	last.Store(100)
	list := newClosedList(&last)
	begin := time.Unix(1000, 0)
	first, second, third := closedAt(begin), closedAt(begin), closedAt(begin)

	list.add(begin, first, second, first) // one connection counts once
	if fresh, number := list.since(0, begin); len(fresh) != 2 || number != 102 {
		t.Errorf("%v, number %d", ids(fresh), number)
	}
	if fresh, number := list.since(101, begin); len(fresh) != 1 || fresh[0] != second || number != 102 {
		t.Errorf("after 101: %v, number %d", ids(fresh), number)
	}
	if fresh, _ := list.since(999, begin); len(fresh) != 2 {
		t.Errorf("a number of another core: %v", ids(fresh))
	}

	list.add(begin.Add(5*time.Second), third)
	if fresh, number := list.since(0, begin.Add(closedKept)); len(fresh) != 1 || fresh[0] != third || number != 103 {
		t.Errorf("after the first two are too old: %v, number %d", ids(fresh), number)
	}
	// What the list forgot does not come back from the box's own list.
	list.addRecent([]*trafficcontrol.TrackerMetadata{first, third}, begin.Add(closedKept))
	if fresh, number := list.since(0, begin.Add(closedKept)); len(fresh) != 1 || number != 103 {
		t.Errorf("forgotten ones are back: %v, number %d", ids(fresh), number)
	}
}

func TestClosedListIsLimited(t *testing.T) {
	list := newClosedList(new(atomic.Uint64))
	begin := time.Unix(1000, 0)
	for range closedLimit + 20 {
		list.add(begin, closedAt(begin))
	}
	fresh, number := list.since(0, begin)
	if len(fresh) != closedLimit || number != closedLimit+20 || len(list.known) != closedLimit {
		t.Errorf("%d kept, %d known, number %d", len(fresh), len(list.known), number)
	}
}

func TestClosedListFillsGaps(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		list := newClosedList(new(atomic.Uint64))
		events := make(chan trafficcontrol.ConnectionEvent, 3)
		done := make(chan struct{})
		var everything []*trafficcontrol.TrackerMetadata
		for range 5 {
			everything = append(everything, closedAt(time.Now()))
		}
		// The channel took three of the five before anybody read it.
		for _, connection := range everything[:3] {
			events <- trafficcontrol.ConnectionEvent{Type: trafficcontrol.ConnectionEventClosed, Metadata: connection}
		}
		go list.listen(events, done, func() []*trafficcontrol.TrackerMetadata { return everything })
		synctest.Wait()
		if fresh, _ := list.since(0, time.Now()); len(fresh) != 5 {
			t.Errorf("%d connections, want 5", len(fresh))
		}
		close(done)
	})
}
