// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"testing"
	"time"

	"github.com/sagernet/sing/common/control"
)

func TestOutage(t *testing.T) {
	begin := time.Now()
	at := func(seconds float64) time.Time { return begin.Add(time.Duration(seconds * float64(time.Second))) }
	wifi, cable := &control.Interface{Index: 1, Name: "wifi"}, &control.Interface{Index: 2, Name: "cable"}

	outage, stop := WatchOutage(nil)
	stop()
	outage.note(wifi, at(0))
	outage.note(wifi, at(5))
	if outage.Overlaps(at(0), at(100)) {
		t.Error("nothing happened yet")
	}
	outage.note(nil, at(10))
	outage.note(nil, at(11))
	if !outage.Overlaps(at(50), at(60)) {
		t.Error("the interface is still gone")
	}
	outage.note(wifi, at(20))
	outage.note(cable, at(40))
	tests := []struct {
		from, to float64
		want     bool
	}{
		{0, 8.9, false},
		{0, 9.1, true}, // the monitor may notice late
		{12, 13, true},
		{20, 25, true},
		{20.1, 25, false},
		{30, 39.5, true},
		{40, 41, true},
		{40.1, 50, false},
	}
	for _, test := range tests {
		if got := outage.Overlaps(at(test.from), at(test.to)); got != test.want {
			t.Errorf("%v-%v: %v", test.from, test.to, got)
		}
	}
}
