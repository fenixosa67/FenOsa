// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"errors"
	"slices"
	"strconv"
	"sync/atomic"
	"testing"
	"time"

	"github.com/sagernet/sing-box/adapter"
)

type outcome struct {
	tag string
	err error
}

func outcomes(run func(ctx context.Context, exit *exit) *outcome) (batch[outcome], *inbox[outcome]) {
	published := new(inbox[outcome])
	return batch[outcome]{
		run:     run,
		fail:    func(tag string, err error) *outcome { return &outcome{tag, err} },
		publish: published.put,
	}, published
}

func TestBatchKeepsOrderAndLimit(t *testing.T) {
	const limit = 3
	var all []adapter.Outbound
	var tags []string
	for i := range 12 {
		tags = append(tags, "exit"+strconv.Itoa(i))
		all = append(all, &outbound{tag: tags[i]})
	}
	var running, most atomic.Int32
	test, published := outcomes(func(_ context.Context, exit *exit) *outcome {
		if now := running.Add(1); now > most.Load() {
			most.Store(now)
		}
		time.Sleep(15 * time.Millisecond)
		running.Add(-1)
		return &outcome{tag: exit.tag}
	})
	results := test.start(t.Context(), newTestBox(all...), tags, limit)
	for i, result := range results {
		if result.tag != tags[i] || result.err != nil {
			t.Errorf("result %d is %v", i, *result)
		}
	}
	if len(published.Results()) != len(tags) || most.Load() != limit {
		t.Errorf("%d at once", most.Load())
	}
}

func TestBatchOfBadTags(t *testing.T) {
	box := newTestBox(&outbound{tag: "good"}, &outbound{tag: "broken"})
	XrayFailures{"broken": errors.New("xray says no"), "gone": errors.New("not shown")}.Register(box.ctx)
	test, published := outcomes(func(_ context.Context, exit *exit) *outcome { return &outcome{tag: exit.tag} })
	results := test.start(t.Context(), box, []string{"gone", "good", "broken"}, 1)
	want := []string{"no outbound with tag gone found", "", "xray says no"}
	for i, result := range results {
		if text := errorText(result.err); text != want[i] {
			t.Errorf("%s: %q", result.tag, text)
		}
	}
	if got := published.Results(); len(got) != 3 {
		t.Errorf("%d published", len(got))
	}
}

func errorText(err error) string {
	if err == nil {
		return ""
	}
	return err.Error()
}

func TestCancelledBatch(t *testing.T) {
	ctx, cancel := context.WithCancel(t.Context())
	test, published := outcomes(func(ctx context.Context, exit *exit) *outcome {
		cancel()
		<-ctx.Done()
		return &outcome{exit.tag, ctx.Err()}
	})
	box := newTestBox(&outbound{tag: "a"}, &outbound{tag: "b"}, &outbound{tag: "c"})
	results := test.start(ctx, box, []string{"a", "b", "c"}, 1)
	if results[0].err != context.Canceled || results[1].err != ErrTestAborted || results[2].err != ErrTestAborted {
		t.Error(results[0].err, results[1].err, results[2].err)
	}
	if got := published.Results(); len(got) != 1 || got[0] != results[0] {
		t.Errorf("%d published", len(got))
	}
}

func TestInboxGivesOnce(t *testing.T) {
	var box inbox[int]
	numbers := make([]*int, 4)
	for i := range numbers {
		numbers[i] = &i
		box.put(numbers[i])
	}
	box.drop(numbers[1:3])
	if got := box.Results(); !slices.Equal(got, []*int{numbers[0], numbers[3]}) {
		t.Errorf("%d left", len(got))
	}
	if got := box.Results(); len(got) != 0 {
		t.Errorf("%d given twice", len(got))
	}
}

func TestCancelTestsEndsOnlyTheCurrent(t *testing.T) {
	CancelTests()
	first := TestContext()
	if first != TestContext() {
		t.Error("two contexts at once")
	}
	CancelTests()
	if first.Err() == nil || TestContext().Err() != nil {
		t.Error("wrong context cancelled")
	}
}

func TestConcurrencyOf(t *testing.T) {
	for wanted, got := range map[int]int{-1: 100, 0: 100, 1: 1, 499: 499, 500: 100, 9000: 100} {
		if n := concurrencyOf(wanted); n != got {
			t.Errorf("%d: %d", wanted, n)
		}
	}
}
