// FenOsa · 2026-12-23 · GPL-3.0

package rulesets

import (
	"context"
	"errors"
	"sync/atomic"
	"testing"
	"time"

	"github.com/sagernet/sing-box/adapter"
)

type localSet struct{ adapter.RuleSet }

type remoteSet struct {
	adapter.UpdatableRuleSet
	name   string
	update func(ctx context.Context) error
}

func (s remoteSet) Name() string                     { return s.name }
func (s remoteSet) Update(ctx context.Context) error { return s.update(ctx) }

type fakeRouter struct {
	adapter.Router
	sets []adapter.RuleSet
}

func (r fakeRouter) RuleSets() []adapter.RuleSet { return r.sets }

func TestUpdateAll(t *testing.T) {
	fine := func(context.Context) error { return nil }
	broken := func(context.Context) error { return errors.New("no route") }
	updated, text := UpdateAll(context.Background(), fakeRouter{sets: []adapter.RuleSet{
		remoteSet{name: "z", update: broken}, localSet{}, remoteSet{name: "b", update: fine}, remoteSet{name: "a", update: broken},
	}})
	if updated != 1 || text != "a: no route\nz: no route" {
		t.Errorf("%d %q", updated, text)
	}
	if updated, text = UpdateAll(context.Background(), fakeRouter{}); updated != 0 || text != "" {
		t.Errorf("nothing to update: %d %q", updated, text)
	}
}

func TestUpdateAllDownloadsAFewAtOnce(t *testing.T) {
	var now, most atomic.Int32
	var sets []adapter.RuleSet
	for range 23 {
		sets = append(sets, remoteSet{name: "x", update: func(ctx context.Context) error {
			most.Store(max(most.Load(), now.Add(1)))
			defer now.Add(-1)
			if deadline, ok := ctx.Deadline(); !ok || time.Until(deadline) > totalTimeout {
				return errors.New("no deadline")
			}
			time.Sleep(5 * time.Millisecond)
			return nil
		}})
	}
	if updated, text := UpdateAll(context.Background(), fakeRouter{sets: sets}); updated != 23 || text != "" {
		t.Errorf("%d %q", updated, text)
	}
	if most.Load() > downloads {
		t.Errorf("%d downloads at once", most.Load())
	}
}
