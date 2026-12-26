// FenOsa · 2026-12-26 · GPL-3.0

package rpc

import (
	"errors"
	"testing"
	"time"

	"FenOsaCore/internal/probe"
)

func TestDescribeLatency(t *testing.T) {
	for _, c := range []struct {
		took time.Duration
		err  error
		want int32
	}{
		{300 * time.Microsecond, nil, 1},
		{45 * time.Millisecond, nil, 45},
		{0, errors.New("timeout"), 0},
	} {
		if got := describeLatency("proxy", &probe.URLTestResult{Duration: c.took, Error: c.err}).GetLatencyMs(); got != c.want {
			t.Errorf("%v, %v: %d ms instead of %d", c.took, c.err, got, c.want)
		}
	}
}
