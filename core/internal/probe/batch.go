// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"slices"
	"sync"
	"time"
)

// startPause keeps a large batch from opening all its connections in one moment.
const startPause = 2 * time.Millisecond

// inbox holds results until the window fetches them. It gives out every result once.
type inbox[T any] struct {
	mu      sync.Mutex
	waiting []*T
}

func (i *inbox[T]) put(result *T) {
	i.mu.Lock()
	defer i.mu.Unlock()
	i.waiting = append(i.waiting, result)
}

// Results fetches what has come in since the last call.
func (i *inbox[T]) Results() []*T {
	i.mu.Lock()
	defer i.mu.Unlock()
	fetched := i.waiting
	i.waiting = nil
	return fetched
}

// drop takes back results that nobody has fetched. A batch returns its results itself in the end, and the next batch
// has the same tags: what stays here would be taken for a result of that one.
func (i *inbox[T]) drop(results []*T) {
	mine := make(map[*T]bool, len(results))
	for _, result := range results {
		mine[result] = true
	}
	i.mu.Lock()
	defer i.mu.Unlock()
	i.waiting = slices.DeleteFunc(i.waiting, func(result *T) bool { return mine[result] })
}

// batch does the same test with many exits.
type batch[T any] struct {
	run     func(ctx context.Context, exit *exit) *T
	fail    func(tag string, err error) *T
	publish func(*T)
}

// start returns one result per tag, in the order of tags. Results are published as they come, except for the tests
// that ctx kept from beginning: those have measured nothing.
func (b batch[T]) start(ctx context.Context, box Box, tags []string, concurrency int) []*T {
	results := make([]*T, len(tags))
	slots := make(chan struct{}, concurrency)
	var wait sync.WaitGroup
	for i, tag := range tags {
		if !enter(ctx, slots) {
			results[i] = b.fail(tag, ErrTestAborted)
			continue
		}
		wait.Go(func() {
			defer func() { <-slots }()
			results[i] = b.one(ctx, box, tag)
			b.publish(results[i])
		})
	}
	wait.Wait()
	return results
}

func (b batch[T]) one(ctx context.Context, box Box, tag string) *T {
	exit, err := newExit(box, tag)
	if err != nil {
		return b.fail(tag, err)
	}
	return b.run(ctx, exit)
}

// enter waits for a slot and reports false if ctx ends before.
func enter(ctx context.Context, slots chan struct{}) bool {
	if ctx.Err() != nil {
		return false
	}
	time.Sleep(startPause)
	select {
	case slots <- struct{}{}:
	case <-ctx.Done():
		return false
	}
	if ctx.Err() != nil { // both were possible, and select takes either
		<-slots
		return false
	}
	return true
}

func concurrencyOf(wanted int) int {
	if wanted <= 0 || wanted >= tooMuchConcurrency {
		return defaultConcurrency
	}
	return wanted
}
