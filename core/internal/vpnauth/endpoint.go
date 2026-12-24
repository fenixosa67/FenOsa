// FenOsa · 2026-12-23 · GPL-3.0

package vpnauth

import (
	"context"
	"errors"
	"slices"
	"sync"
	"time"

	"github.com/sagernet/sing-box/adapter"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/service"
)

// Endpoint is an openvpn, openconnect or ikev2 endpoint.
type Endpoint struct {
	tag    string
	client client
}

// Updated is closed at the next change of the status.
func (e *Endpoint) Updated() <-chan struct{} {
	return e.client.StatusUpdated()
}

// Snapshot is the status as it is now.
func (e *Endpoint) Snapshot() *Status {
	return e.client.status(e.tag)
}

// Lookup finds an endpoint of any type in the box with the service context boxCtx.
func Lookup(boxCtx context.Context, tag string) (adapter.Endpoint, error) {
	manager := service.FromContext[adapter.EndpointManager](boxCtx)
	if manager == nil {
		return nil, E.New("nil endpoint manager")
	}
	endpoint, found := manager.Get(tag)
	if !found {
		return nil, E.New("endpoint not found: " + tag)
	}
	return endpoint, nil
}

// Resolve is Lookup for the three types this package knows.
func Resolve(boxCtx context.Context, tag string) (*Endpoint, error) {
	endpoint, err := Lookup(boxCtx, tag)
	if err != nil {
		return nil, err
	}
	client, ok := clientOf(endpoint)
	if !ok {
		return nil, E.New("endpoint is not an openvpn/openconnect/ikev2 client: " + tag)
	}
	return &Endpoint{tag, client}, nil
}

// Tags lists the endpoints that Resolve accepts, sorted.
func Tags(boxCtx context.Context) []string {
	manager := service.FromContext[adapter.EndpointManager](boxCtx)
	if manager == nil {
		return nil
	}
	var tags []string
	for _, endpoint := range manager.Endpoints() {
		if _, ok := clientOf(endpoint); ok {
			tags = append(tags, endpoint.Tag())
		}
	}
	slices.Sort(tags)
	return tags
}

// Await waits up to timeout until the endpoint is connected, has failed or asks something; with no timeout it does not
// wait at all.
func Await(ctx context.Context, endpoint *Endpoint, timeout time.Duration) *Status {
	if timeout <= 0 {
		return endpoint.Snapshot()
	}
	expired := time.NewTimer(timeout)
	defer expired.Stop()
	for {
		// The channel first, the status second: a change between the two must not be missed.
		updated := endpoint.Updated()
		status := endpoint.Snapshot()
		if settled(status) {
			return status
		}
		select {
		case <-updated:
			continue
		case <-expired.C:
		case <-ctx.Done():
		}
		return status
	}
}

// settled reports whether waiting longer is of no use. An endpoint with a question waits for the user, not for time.
func settled(status *Status) bool {
	return status.Connected || status.State == StateError || status.Challenge != nil
}

// Collect awaits all endpoints at once and returns their statuses in the order of tags. A tag that is no such endpoint
// gets a status with the reason as its error.
func Collect(ctx context.Context, boxCtx context.Context, tags []string, timeout time.Duration) []*Status {
	statuses := make([]*Status, len(tags))
	var waits sync.WaitGroup
	for i, tag := range tags {
		endpoint, err := Resolve(boxCtx, tag)
		if err != nil {
			statuses[i] = &Status{Tag: tag, Error: err.Error()}
			continue
		}
		waits.Go(func() { statuses[i] = Await(ctx, endpoint, timeout) })
	}
	waits.Wait()
	return statuses
}

// Submit answers the challenge with this id.
func Submit(boxCtx context.Context, tag string, id string, answer Answer) error {
	return settle(boxCtx, tag, "submit", id, func(c client) error { return c.submit(id, answer) })
}

// Cancel gives the challenge with this id up.
func Cancel(boxCtx context.Context, tag string, id string) error {
	return settle(boxCtx, tag, "cancel", id, func(c client) error { return c.cancel(id) })
}

func settle(boxCtx context.Context, tag, action, id string, do func(client) error) error {
	endpoint, err := Resolve(boxCtx, tag)
	if err != nil {
		return err
	}
	err = do(endpoint.client)
	var own refusal
	if err == nil || errors.As(err, &own) {
		return err
	}
	return E.Cause(err, action, " challenge ", id, " on ", tag)
}
