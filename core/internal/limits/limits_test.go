// FenOsa · 2026-12-26 · GPL-3.0

package limits

import (
	"slices"
	"sync/atomic"
	"testing"
	"time"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
)

func connectionOver(network string) *trafficcontrol.TrackerMetadata {
	return &trafficcontrol.TrackerMetadata{
		ID: uuid.Must(uuid.NewV4()), Metadata: adapter.InboundContext{Network: network}, Upload: new(atomic.Int64), Download: new(atomic.Int64),
	}
}

func TestLimits(t *testing.T) {
	a, b, c, d := connectionOver("tcp"), connectionOver("tcp"), connectionOver("tcp"), connectionOver("udp")
	all := []*trafficcontrol.TrackerMetadata{a, b, c, d}
	begin := time.Now()
	at := func(seconds int) time.Time { return begin.Add(time.Duration(seconds) * time.Second) }
	check := func(keeper *limiter, seconds int, want ...uuid.UUID) {
		t.Helper()
		if got := keeper.excess(all, at(seconds)); !slices.Equal(got, want) {
			t.Errorf("after %d s: %v instead of %v", seconds, got, want)
		}
	}

	counting := &limiter{Limits: Limits{TCP: 2, UDP: 1}}
	all = all[:2]
	check(counting, 0)
	a.Upload.Store(10)
	check(counting, 5)
	all = []*trafficcontrol.TrackerMetadata{a, b, c, d}
	check(counting, 6, b.ID) // silent since the beginning, though it is not the first in the list

	resting := &limiter{Limits: Limits{Idle: 30 * time.Second}}
	check(resting, 0)
	b.Download.Store(1)
	check(resting, 20)
	check(resting, 30, a.ID, c.ID, d.ID)
	check(&limiter{}, 1000)
}
