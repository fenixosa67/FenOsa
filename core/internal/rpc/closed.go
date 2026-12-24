// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"sync"
	"sync/atomic"
	"time"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/common/trafficcontrol"
)

const (
	closedKept  = 10 * time.Second // the window asks at least twice in that time
	closedLimit = 1000
)

// closedList keeps connections for a while after they closed, so that the window can count their last bytes. The box
// has such a list as well, but each garbage collection empties it.
type closedList struct {
	last *atomic.Uint64 // the newest number; it goes on counting from one box to the next

	mutex   sync.Mutex
	entries []closedConnection // oldest first
	known   map[uuid.UUID]struct{}
}

type closedConnection struct {
	number     uint64
	noticed    time.Time
	connection *trafficcontrol.TrackerMetadata
}

func newClosedList(last *atomic.Uint64) *closedList {
	return &closedList{last: last, known: make(map[uuid.UUID]struct{})}
}

// follow fills the list with what traffic reports until the returned function is called.
func (l *closedList) follow(traffic *trafficcontrol.Manager) (stop func()) {
	events, done, err := traffic.SubscribeEvents()
	if err != nil {
		return nil
	}
	l.addRecent(traffic.ClosedConnections(), time.Now())
	go l.listen(events, done, traffic.ClosedConnections)
	return func() { traffic.UnSubscribeEvents(events) }
}

// listen reads the events. The sender throws events away when its channel is full, so after a full channel the box's
// own list has to fill the gap. That waits until the channel is empty, or the next gap would open meanwhile.
func (l *closedList) listen(events <-chan trafficcontrol.ConnectionEvent, done <-chan struct{}, all func() []*trafficcontrol.TrackerMetadata) {
	missed := false
	for {
		select {
		case <-done:
			return
		case event := <-events:
			if len(events) >= cap(events)-1 {
				missed = true
			}
			if event.Type == trafficcontrol.ConnectionEventClosed {
				l.add(time.Now(), event.Metadata)
			}
			if missed && len(events) == 0 {
				missed = false
				l.addRecent(all(), time.Now())
			}
		}
	}
}

// addRecent leaves out what closed too long ago: it may have been in the list already and must not come back as new.
func (l *closedList) addRecent(connections []*trafficcontrol.TrackerMetadata, now time.Time) {
	var recent []*trafficcontrol.TrackerMetadata
	for _, connection := range connections {
		if now.Sub(connection.ClosedAt) < closedKept {
			recent = append(recent, connection)
		}
	}
	l.add(now, recent...)
}

func (l *closedList) add(now time.Time, connections ...*trafficcontrol.TrackerMetadata) {
	l.mutex.Lock()
	defer l.mutex.Unlock()
	for _, connection := range connections {
		if _, known := l.known[connection.ID]; known {
			continue
		}
		l.forgetOld(now)
		l.forget(len(l.entries) - closedLimit + 1)
		l.known[connection.ID] = struct{}{}
		l.entries = append(l.entries, closedConnection{number: l.last.Add(1), noticed: now, connection: connection})
	}
}

// since returns the connections with a higher number than seen, oldest first, and the number to ask with next time. A
// number that was never given out counts as 0.
func (l *closedList) since(seen uint64, now time.Time) ([]*trafficcontrol.TrackerMetadata, uint64) {
	l.mutex.Lock()
	defer l.mutex.Unlock()
	l.forgetOld(now)
	last := l.last.Load()
	if seen > last {
		seen = 0
	}
	var fresh []*trafficcontrol.TrackerMetadata
	for _, entry := range l.entries {
		if entry.number > seen {
			fresh = append(fresh, entry.connection)
		}
	}
	return fresh, last
}

func (l *closedList) forgetOld(now time.Time) {
	old := 0
	for old < len(l.entries) && now.Sub(l.entries[old].noticed) >= closedKept {
		old++
	}
	l.forget(old)
}

// forget drops the oldest entries; a number below 1 drops none.
func (l *closedList) forget(amount int) {
	if amount < 1 {
		return
	}
	for _, entry := range l.entries[:amount] {
		delete(l.known, entry.connection.ID)
	}
	clear(l.entries[:amount]) // the array behind the slice would keep them alive
	l.entries = l.entries[amount:]
}
