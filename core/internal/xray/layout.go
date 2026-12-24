// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"encoding/json"
	"errors"
	"fmt"
	"maps"
)

const defaultListenHost = "127.0.0.1"

// layout is a config whose inbounds can be moved to other ports.
type layout struct {
	sections  map[string]json.RawMessage
	inbounds  []map[string]any
	addresses []address // where the config wants its inbounds
}

func parseLayout(config string) (*layout, error) {
	l := &layout{}
	if err := json.Unmarshal([]byte(config), &l.sections); err != nil {
		return nil, fmt.Errorf("xray gate: parse config: %w", err)
	}
	if section, ok := l.sections["inbounds"]; ok {
		if err := json.Unmarshal(section, &l.inbounds); err != nil {
			return nil, fmt.Errorf("xray gate: parse inbounds: %w", err)
		}
	}
	if len(l.inbounds) == 0 {
		return nil, errors.New("xray gate: config has no inbounds to gate")
	}
	for _, inbound := range l.inbounds {
		a := address{host: defaultListenHost}
		if host, _ := inbound["listen"].(string); host != "" {
			a.host = host
		}
		port, _ := inbound["port"].(float64)
		if port <= 0 { // also a range of ports, which is a text
			return nil, errors.New("xray gate: inbound without a fixed port cannot be gated")
		}
		a.port = int(port)
		l.addresses = append(l.addresses, a)
	}
	return l, nil
}

// render writes the config with other ports. Everything but the inbounds stays as it was written, because a user's own
// outbound may hold what a decoder would change.
func (l *layout) render(addresses []address) (string, error) {
	moved := make([]map[string]any, len(l.inbounds))
	for i, inbound := range l.inbounds {
		moved[i] = maps.Clone(inbound)
		moved[i]["port"] = addresses[i].port
	}
	section, err := json.Marshal(moved)
	if err != nil {
		return "", err
	}
	sections := maps.Clone(l.sections)
	sections["inbounds"] = section
	config, err := json.Marshal(sections)
	return string(config), err
}
