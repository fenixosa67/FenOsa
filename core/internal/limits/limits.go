// FenOsa · 2026-12-26 · GPL-3.0

// Package limits closes the connections that are more than the user allows.
package limits

import (
	"cmp"
	"slices"
	"time"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	N "github.com/sagernet/sing/common/network"
)

const interval = time.Second

// Limits are how many connections the user allows at once, and for how long one may carry nothing. 0: no limit.
type Limits struct {
	TCP, UDP int
	Idle     time.Duration
}

// usage is when a connection was last seen to carry something. since decides between those of the same moment.
type usage struct {
	bytes     int64
	at, since time.Time
}

// limiter closes what is over the limits, the connections first that have been silent for the longest time. New ones are never refused: a
// program would show an error at once, while a forgotten connection is not missed.
type limiter struct {
	Limits
	used map[uuid.UUID]usage
}

// Enforce looks after the connections of a box until the returned function is called.
func (l Limits) Enforce(traffic *trafficcontrol.Manager) (stop func()) {
	if l == (Limits{}) {
		return func() {}
	}
	done := make(chan struct{})
	go func() {
		ticker := time.NewTicker(interval)
		defer ticker.Stop()
		keeper := limiter{Limits: l}
		for {
			select {
			case <-done:
				return
			case now := <-ticker.C:
				for _, id := range keeper.excess(traffic.Connections(), now) {
					if connection := traffic.Connection(id); connection != nil {
						_ = connection.Close()
					}
				}
			}
		}
	}()
	return func() { close(done) }
}

// excess names the connections to close.
func (l *limiter) excess(connections []*trafficcontrol.TrackerMetadata, now time.Time) []uuid.UUID {
	used := make(map[uuid.UUID]usage, len(connections))
	var tcp, udp, over []uuid.UUID
	for _, connection := range connections {
		last, known := l.used[connection.ID]
		if !known {
			last.at, last.since = now, connection.CreatedAt
		}
		if bytes := connection.Upload.Load() + connection.Download.Load(); bytes != last.bytes {
			last.bytes, last.at = bytes, now
		}
		used[connection.ID] = last
		switch {
		case l.Idle > 0 && now.Sub(last.at) >= l.Idle:
			over = append(over, connection.ID)
		case connection.Metadata.Network == N.NetworkUDP:
			udp = append(udp, connection.ID)
		default:
			tcp = append(tcp, connection.ID)
		}
	}
	l.used = used
	return slices.Concat(over, l.oldest(tcp, l.TCP), l.oldest(udp, l.UDP))
}

func (l *limiter) oldest(ids []uuid.UUID, limit int) []uuid.UUID {
	if limit <= 0 || len(ids) <= limit {
		return nil
	}
	slices.SortStableFunc(ids, func(a, b uuid.UUID) int {
		return cmp.Or(l.used[a].at.Compare(l.used[b].at), l.used[a].since.Compare(l.used[b].since))
	})
	return ids[:len(ids)-limit]
}
