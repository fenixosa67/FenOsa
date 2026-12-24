// FenOsa · 2026-12-23 · GPL-3.0

package vpnauth

import (
	"github.com/sagernet/sing-box/adapter"
	E "github.com/sagernet/sing/common/exceptions"
)

// client is what the three protocols have in common.
type client interface {
	StatusUpdated() <-chan struct{}
	status(tag string) *Status
	submit(id string, answer Answer) error
	cancel(id string) error
}

// refusal is an error of ours, not of the endpoint: it is shown without naming the challenge.
type refusal struct{ error }

func clientOf(endpoint adapter.Endpoint) (client, bool) {
	switch endpoint := endpoint.(type) {
	case adapter.OpenVPNEndpoint:
		return openVPN{endpoint}, true
	case adapter.OpenConnectEndpoint:
		return openConnect{endpoint}, true
	case adapter.IKEv2Endpoint:
		return ikev2{endpoint}, true
	}
	return nil, false
}

type openVPN struct{ adapter.OpenVPNEndpoint }

func (c openVPN) status(tag string) *Status {
	return openVPNStatus(tag, c.OpenVPNStatus())
}

func (c openVPN) submit(id string, answer Answer) error {
	return c.CompleteChallenge(id, adapter.OpenVPNChallengeResponse{
		Username: answer.Username,
		Password: answer.Password,
		Secret:   answer.Secret,
	})
}

func (c openVPN) cancel(id string) error {
	return c.CancelChallenge(id)
}

type openConnect struct{ adapter.OpenConnectEndpoint }

func (c openConnect) status(tag string) *Status {
	return openConnectStatus(tag, c.OpenConnectStatus())
}

func (c openConnect) submit(id string, answer Answer) error {
	// A browser sign-in takes the browser's result; a form would tell the server nothing.
	if open := c.OpenConnectStatus().AuthChallenge; open != nil && open.ID == id && open.Browser != nil {
		return refusal{E.New("openconnect browser (SSO) authentication is not supported")}
	}
	values := answer.FormValues
	if values == nil {
		values = map[string]string{}
	}
	return c.CompleteAuthChallenge(id, adapter.OpenConnectAuthResponse{
		Form: &adapter.OpenConnectAuthFormResponse{Values: values},
	})
}

func (c openConnect) cancel(id string) error {
	return c.CancelAuthChallenge(id)
}

// ikev2 signs in with what the config has and asks nothing.
type ikev2 struct{ adapter.IKEv2Endpoint }

func (c ikev2) status(tag string) *Status {
	return ikev2Status(tag, c.IKEv2Status())
}

func (c ikev2) submit(string, Answer) error { return c.noChallenges() }
func (c ikev2) cancel(string) error         { return c.noChallenges() }

func (c ikev2) noChallenges() error {
	return refusal{E.New("ikev2 endpoint raises no sign-in challenges: " + c.Tag())}
}
