// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"slices"
	"sync"

	"FenOsaCore/internal/rulematch"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
)

// itemCache remembers which entries of its rule caught a connection. Neither the rule nor what is known about the
// connection ever changes, and the window asks every second.
type itemCache struct {
	mutex   sync.Mutex
	entries map[adapter.Rule][]rulematch.Entry
	found   map[uuid.UUID]string // never changed once it is here, only replaced
}

// matchedItems tells for each connection what its rule matched on, such as "domain_suffix=github.com". Connections that
// are not asked for any more are forgotten.
func (s *session) matchedItems(connections []*trafficcontrol.TrackerMetadata) map[uuid.UUID]string {
	s.items.mutex.Lock()
	defer s.items.mutex.Unlock()
	found := make(map[uuid.UUID]string, len(connections))
	for _, connection := range connections {
		if connection.Rule == nil {
			continue
		}
		text, known := s.items.found[connection.ID]
		if !known {
			text = rulematch.Matched(s.entriesOf(connection.Rule), connection.Metadata)
		}
		found[connection.ID] = text
	}
	s.items.found = found
	return found
}

// entriesOf takes a rule apart, once for each rule. The caller holds the cache's lock.
func (s *session) entriesOf(rule adapter.Rule) []rulematch.Entry {
	entries, known := s.items.entries[rule]
	if known {
		return entries
	}
	// The router has one rule for each one in the configuration, in the same order.
	router := s.Router()
	if index := slices.Index(router.Rules(), rule); index >= 0 && index < len(s.rules) {
		entries = rulematch.Entries(s.rules[index], router.RuleSet)
	}
	if s.items.entries == nil {
		s.items.entries = make(map[adapter.Rule][]rulematch.Entry)
	}
	s.items.entries[rule] = entries
	return entries
}
