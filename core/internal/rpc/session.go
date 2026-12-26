// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"
	"log"

	"FenOsaCore/internal/boxmain"
	"FenOsaCore/internal/limits"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/service"
)

// The window looks for this text.
var errNotRunning = errors.New("Instance is not running")

// session is a started box with all that the core remembers about it, so nothing of it can be mixed up with the box
// that follows.
type session struct {
	*boxmain.Box
	cancel context.CancelFunc
	rules  []option.Rule // the route rules it was built from, one for each rule of its router

	closed        *closedList
	stopFollowing func()
	items         itemCache
}

func (c *core) newSession(box *boxmain.Box, cancel context.CancelFunc, rules []option.Rule, allowed limits.Limits) *session {
	s := &session{Box: box, cancel: cancel, rules: rules, closed: newClosedList(&c.lastClosed)}
	if traffic := s.traffic(); traffic != nil {
		stopList, stopLimits := s.closed.follow(traffic), allowed.Enforce(traffic)
		s.stopFollowing = func() {
			stopLimits()
			if stopList != nil {
				stopList()
			}
		}
	}
	return s
}

// traffic counts the bytes and knows the connections. It is nil in a box without that part.
func (s *session) traffic() *trafficcontrol.Manager {
	return service.PtrFromContext[trafficcontrol.Manager](s.Context())
}

// tags names everything that traffic can leave through.
func (s *session) tags() ([]string, error) {
	outbounds := service.FromContext[adapter.OutboundManager](s.Context())
	if outbounds == nil {
		log.Println("Failed to get outbound manager")
		return nil, E.New("nil outbound manager")
	}
	endpoints := service.FromContext[adapter.EndpointManager](s.Context())
	if endpoints == nil {
		log.Println("Failed to get endpoint manager")
		return nil, E.New("nil endpoint manager")
	}
	var tags []string
	for _, outbound := range outbounds.Outbounds() {
		tags = append(tags, outbound.Tag())
	}
	for _, endpoint := range endpoints.Endpoints() {
		tags = append(tags, endpoint.Tag())
	}
	return tags, nil
}

// publish makes next the box that all questions are about and returns the one before; either can be nil.
func (c *core) publish(next *session) *session {
	previous := c.box.Swap(next)
	if previous != nil && previous.stopFollowing != nil {
		previous.stopFollowing()
	}
	return previous
}
