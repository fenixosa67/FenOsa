// FenOsa · 2026-12-23 · GPL-3.0

// Package rulesets downloads the remote rule sets of a running box again when the user asks for it.
package rulesets

import (
	"context"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/sagernet/sing-box/adapter"
)

const (
	// For the whole update, not for one download.
	totalTimeout = 60 * time.Second
	downloads    = 5
)

// UpdateAll refreshes every rule set that can be refreshed. It returns how many were and one "name: reason" line per
// failure, sorted.
func UpdateAll(ctx context.Context, router adapter.Router) (updated int32, errorText string) {
	ctx, cancel := context.WithTimeout(ctx, totalTimeout)
	defer cancel()

	sets := updatable(router.RuleSets())
	failures := make([]string, len(sets))
	var next atomic.Int64
	var workers sync.WaitGroup
	for range min(downloads, len(sets)) {
		workers.Go(func() {
			for i := int(next.Add(1)) - 1; i < len(sets); i = int(next.Add(1)) - 1 {
				if err := sets[i].Update(ctx); err != nil {
					failures[i] = sets[i].Name() + ": " + err.Error()
				}
			}
		})
	}
	workers.Wait()

	failures = slices.DeleteFunc(failures, func(line string) bool { return line == "" })
	slices.Sort(failures)
	return int32(len(sets) - len(failures)), strings.Join(failures, "\n")
}

func updatable(all []adapter.RuleSet) []adapter.UpdatableRuleSet {
	var sets []adapter.UpdatableRuleSet
	for _, ruleSet := range all {
		if set, ok := ruleSet.(adapter.UpdatableRuleSet); ok {
			sets = append(sets, set)
		}
	}
	return sets
}
