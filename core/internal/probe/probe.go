// FenOsa · 2026-12-23 · GPL-3.0

// Package probe tests exits of a box: whether they answer, which address and country they have and how fast they are.
package probe

import (
	"context"
	"errors"
	"sync"
	"time"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/option"
)

// Box is what a test needs of a running instance.
type Box interface {
	Context() context.Context
	Outbound() adapter.OutboundManager
}

// ErrTestAborted is the result of a test that never began. The window looks for this text.
var ErrTestAborted = errors.New("test aborted")

// The window counts on these limits when it waits for a batch.
const (
	defaultRequestTimeout = 5 * time.Second
	defaultConcurrency    = 100
	tooMuchConcurrency    = 500
)

// tests is the context of all tests that run now.
var tests struct {
	mu   sync.Mutex
	ctx  context.Context // nil after CancelTests
	stop context.CancelFunc
}

// TestContext returns the context that the next CancelTests ends.
func TestContext() context.Context {
	tests.mu.Lock()
	defer tests.mu.Unlock()
	if tests.ctx == nil {
		tests.ctx, tests.stop = context.WithCancel(context.Background())
	}
	return tests.ctx
}

// CancelTests ends the running tests. Later ones are not affected.
func CancelTests() {
	tests.mu.Lock()
	defer tests.mu.Unlock()
	if tests.ctx != nil {
		tests.stop()
		tests.ctx, tests.stop = nil, nil
	}
}

type liveInstance struct{}

// LiveInstance marks tests of the instance that the user is connected with. Its own DNS looks names up through the
// tunnel already, and remembers them.
func LiveInstance(ctx context.Context) context.Context {
	return context.WithValue(ctx, liveInstance{}, true)
}

func isLive(ctx context.Context) bool {
	return ctx.Value(liveInstance{}) != nil
}

// An endpoint starts three goroutines per processor for its cryptography. A test box with a hundred profiles would have
// thousands of them.
const testWireGuardWorkers = 2

// LimitWireGuardWorkers keeps a number that the config sets itself.
func LimitWireGuardWorkers(options *option.Options) {
	for _, endpoint := range options.Endpoints {
		if wireGuard, ok := endpoint.Options.(*option.WireGuardEndpointOptions); ok && wireGuard.Workers == 0 {
			wireGuard.Workers = testWireGuardWorkers
		}
	}
}
