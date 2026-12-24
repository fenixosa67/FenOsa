// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"time"

	"FenOsaCore/gen"
	"FenOsaCore/internal/vpnauth"
)

// QueryVPNStatus tells about the OpenVPN, OpenConnect and IKEv2 tunnels, by default about all of them.
func (c *core) QueryVPNStatus(ctx context.Context, in *gen.VPNStatusRequest) (*gen.VPNStatusResponse, error) {
	running, tags := c.box.Load(), in.GetEndpointTags()
	if running == nil {
		return &gen.VPNStatusResponse{Results: withoutBox(tags)}, nil
	}
	if len(tags) == 0 {
		tags = vpnauth.Tags(running.Context())
	}
	timeout := milliseconds(in.GetTimeoutMs())
	return &gen.VPNStatusResponse{Results: tunnels(ctx, running.Context(), tags, timeout)}, nil
}

func withoutBox(tags []string) []*gen.VPNEndpointStatus {
	var results []*gen.VPNEndpointStatus
	for _, tag := range tags {
		results = append(results, &gen.VPNEndpointStatus{
			Tag:       &tag,
			Error:     new(errNotRunning.Error()),
			Connected: new(false),
		})
	}
	return results
}

// tunnels asks for the state of each tunnel of a box, and waits up to timeout for one that is still connecting.
func tunnels(ctx, box context.Context, tags []string, timeout time.Duration) []*gen.VPNEndpointStatus {
	var results []*gen.VPNEndpointStatus
	for _, status := range vpnauth.Collect(ctx, box, tags, timeout) {
		results = append(results, describeTunnel(status))
	}
	return results
}

// SubmitVPNChallenge hands over what the user typed when a tunnel asked for it.
func (c *core) SubmitVPNChallenge(_ context.Context, in *gen.SubmitVPNChallengeRequest) (*gen.ErrorResp, error) {
	return c.challenge(func(box context.Context) error {
		return vpnauth.Submit(box, in.GetEndpointTag(), in.GetChallengeId(), vpnauth.Answer{
			Username:   in.GetUsername(),
			Password:   in.GetPassword(),
			Secret:     in.GetSecret(),
			FormValues: in.GetFormValues(),
		})
	})
}

func (c *core) CancelVPNChallenge(_ context.Context, in *gen.SubmitVPNChallengeRequest) (*gen.ErrorResp, error) {
	return c.challenge(func(box context.Context) error {
		return vpnauth.Cancel(box, in.GetEndpointTag(), in.GetChallengeId())
	})
}

func (c *core) challenge(answer func(box context.Context) error) (*gen.ErrorResp, error) {
	running := c.box.Load()
	if running == nil {
		return outcome(errNotRunning), nil
	}
	return outcome(answer(running.Context())), nil
}

func describeTunnel(status *vpnauth.Status) *gen.VPNEndpointStatus {
	described := &gen.VPNEndpointStatus{
		Tag:            &status.Tag,
		State:          &status.State,
		Error:          &status.Error,
		AuthFailed:     &status.AuthFailed,
		Connected:      &status.Connected,
		ConnectedSince: &status.ConnectedSince,
		Server:         &status.Server,
		Network:        &status.Network,
		Cipher:         &status.Cipher,
		Mtu:            &status.MTU,
		Ipv4:           status.IPv4,
		Ipv6:           status.IPv6,
		Dns:            status.DNS,
		Routes:         status.Routes,
		ExcludedRoutes: status.ExcludedRoutes,
		SearchDomains:  status.SearchDomains,
	}
	if status.Challenge != nil {
		described.Challenge = describeChallenge(status.Challenge)
	}
	return described
}

func describeChallenge(challenge *vpnauth.Challenge) *gen.VPNChallenge {
	described := &gen.VPNChallenge{
		EndpointTag: &challenge.EndpointTag,
		Id:          &challenge.ID,
		Kind:        &challenge.Kind,
		Username:    &challenge.Username,
		Message:     &challenge.Message,
		Banner:      &challenge.Banner,
		Error:       &challenge.Error,
		Url:         &challenge.URL,
		Echo:        &challenge.Echo,
		Deadline:    &challenge.Deadline,
	}
	for _, field := range challenge.Fields {
		described.Fields = append(described.Fields, describeField(field))
	}
	return described
}

func describeField(field vpnauth.Field) *gen.VPNChallengeField {
	described := &gen.VPNChallengeField{
		SubmissionKey: &field.SubmissionKey,
		Name:          &field.Name,
		Label:         &field.Label,
		Kind:          &field.Kind,
		Value:         &field.Value,
	}
	for _, choice := range field.Options {
		described.Options = append(described.Options, &gen.VPNChallengeChoice{Value: &choice.Value, Label: &choice.Label})
	}
	return described
}
