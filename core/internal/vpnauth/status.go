// FenOsa · 2026-12-23 · GPL-3.0

package vpnauth

import (
	"cmp"
	"fmt"
	"slices"
	"strings"
	"time"

	"github.com/sagernet/sing-box/adapter"
)

// How the protocol libraries word a refused login: sing-openvpn and sing-openconnect the same way, sing-ikev2 another.
const (
	loginRefused      = "authentication failed"
	ikev2LoginRefused = "IKEv2 client authentication failed"
)

func openVPNStatus(tag string, in adapter.OpenVPNStatus) *Status {
	out := &Status{
		Tag:        tag,
		State:      in.State,
		Error:      in.Error,
		Connected:  in.State == adapter.OpenVPNStateConnected && in.TunnelInfo != nil,
		AuthFailed: in.State == StateError && hasPart(in.Error, loginRefused),
	}
	if tunnel := in.TunnelInfo; tunnel != nil {
		out.IPv4, out.IPv6, out.DNS = texts(tunnel.IPv4), texts(tunnel.IPv6), texts(tunnel.DNS)
		out.MTU = int32(tunnel.MTU)
		out.ConnectedSince = unixOrZero(tunnel.ConnectedSince)
		out.Server, out.Network, out.Cipher = tunnel.Server, tunnel.Network, tunnel.Cipher
		out.Routes, out.ExcludedRoutes = texts(tunnel.Routes), texts(tunnel.ExcludedRoutes)
		out.SearchDomains = slices.Clone(tunnel.SearchDomains)
	}
	if in.Challenge != nil {
		out.Challenge = openVPNChallenge(tag, in.Challenge)
	}
	return out
}

func openConnectStatus(tag string, in adapter.OpenConnectStatus) *Status {
	out := &Status{
		Tag:        tag,
		State:      in.State,
		Error:      in.Error,
		Connected:  in.State == adapter.OpenConnectStateConnected && in.TunnelInfo != nil,
		AuthFailed: in.State == StateError && hasPart(in.Error, loginRefused),
	}
	if tunnel := in.TunnelInfo; tunnel != nil {
		out.IPv4, out.IPv6, out.DNS = texts(tunnel.IPv4), texts(tunnel.IPv6), texts(tunnel.DNS)
		out.MTU = int32(tunnel.MTU)
		out.ConnectedSince = unixOrZero(tunnel.ConnectedSince)
		out.Server, out.Network = tunnel.Server, tunnel.Transport
		out.Routes, out.ExcludedRoutes = texts(tunnel.Routes), texts(tunnel.ExcludedRoutes)
		out.SearchDomains = slices.Clone(tunnel.SearchDomains)
	}
	if in.AuthChallenge != nil {
		out.Challenge = openConnectChallenge(tag, in.AuthChallenge)
	}
	return out
}

// ikev2Status also shows the last failed attempt while the endpoint is still connecting: sing-ikev2 tries for ever and
// says nowhere else what is wrong.
func ikev2Status(tag string, in adapter.IKEv2Status) *Status {
	out := &Status{
		Tag:        tag,
		State:      in.State,
		Error:      cmp.Or(in.Error, in.LastError),
		Connected:  in.State == adapter.IKEv2StateConnected && in.TunnelInfo != nil,
		AuthFailed: in.State == StateError && hasPart(in.Error, ikev2LoginRefused),
	}
	if tunnel := in.TunnelInfo; tunnel != nil {
		out.IPv4, out.IPv6, out.DNS = texts(tunnel.IPv4), texts(tunnel.IPv6), texts(tunnel.DNS)
		out.MTU = int32(tunnel.MTU)
		out.ConnectedSince = unixOrZero(tunnel.ConnectedSince)
		out.Server, out.Network = tunnel.Server, tunnel.Transport
	}
	return out
}

func openVPNChallenge(tag string, in *adapter.OpenVPNChallenge) *Challenge {
	return &Challenge{
		EndpointTag: tag,
		ID:          in.ID,
		Kind:        in.Kind,
		Username:    in.Username,
		// A credentials challenge has only the second text, every other kind only the first.
		Message:  cmp.Or(in.Message, in.SecretMessage),
		Error:    in.PreviousError,
		URL:      in.URL,
		Echo:     in.Echo,
		Deadline: unixOrZero(in.Deadline),
	}
}

func openConnectChallenge(tag string, in *adapter.OpenConnectAuthChallenge) *Challenge {
	out := &Challenge{
		EndpointTag: tag,
		ID:          in.ID,
		Banner:      in.Banner,
		Message:     in.Message,
		Error:       in.Error,
	}
	if in.Browser != nil {
		out.Kind = KindBrowser
		out.URL = cmp.Or(in.Browser.URL, in.Browser.FinalURL)
	} else if in.Form != nil {
		out.Kind = KindForm
		for _, field := range in.Form.Fields {
			out.Fields = append(out.Fields, formField(field))
		}
	}
	return out
}

func formField(in adapter.OpenConnectAuthFormField) Field {
	out := Field{
		SubmissionKey: in.SubmissionKey,
		Name:          in.Name,
		Label:         in.Label,
		Kind:          in.Kind,
		Value:         in.Value,
	}
	for _, choice := range in.Options {
		out.Options = append(out.Options, Choice{Value: choice.Value, Label: choice.Label})
	}
	return out
}

// hasPart looks for want as a whole part of an error chain, so that "tls-crypt-v2 client key authentication failed" is
// no refused login.
func hasPart(chain, want string) bool {
	for _, joined := range strings.Split(chain, " | ") {
		for _, part := range strings.Split(joined, ": ") {
			if strings.TrimLeft(part, "(") == want {
				return true
			}
		}
	}
	return false
}

func texts[T fmt.Stringer](values []T) []string {
	out := make([]string, len(values))
	for i, value := range values {
		out[i] = value.String()
	}
	return out
}

func unixOrZero(t time.Time) int64 {
	if t.IsZero() {
		return 0
	}
	return t.Unix()
}
