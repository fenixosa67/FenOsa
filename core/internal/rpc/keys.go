// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"time"

	"FenOsaCore/gen"
	"FenOsaCore/internal/amnezia"
	"FenOsaCore/internal/warp"
)

// registerTimeout is for the registration itself, and once more for each server that may have to be tried.
const registerTimeout = 10 * time.Second

func (c *core) WarpRegister(ctx context.Context, in *gen.WarpRegisterRequest) (*gen.WarpRegisterResponse, error) {
	servers := in.GetApiHosts()
	ctx, cancel := context.WithTimeout(ctx, time.Duration(1+warp.HostCount(servers))*registerTimeout)
	defer cancel()
	identity, err := warp.Register(ctx, in.GetTunnelType(), in.GetProxy(), servers, warp.TLSFragmentOptions{
		Fragment:       in.GetTlsFragment(),
		RecordFragment: in.GetTlsRecordFragment(),
		FallbackDelay:  in.GetTlsFragmentFallbackDelay(),
	}, nil)
	if err != nil {
		return &gen.WarpRegisterResponse{Error: new(err.Error())}, nil
	}
	answer := &gen.WarpRegisterResponse{
		DeviceId:      &identity.DeviceID,
		Token:         &identity.Token,
		License:       &identity.License,
		Ipv4:          &identity.IPv4,
		Ipv6:          &identity.IPv6,
		PrivateKey:    &identity.PrivateKey,
		PeerPublicKey: &identity.PeerPublicKey,
		Endpoint:      &identity.Endpoint,
	}
	for _, value := range identity.Reserved {
		answer.Reserved = append(answer.Reserved, int32(value))
	}
	return answer, nil
}

// GenQuicSignature makes the packets that AmneziaWG sends first, so that a tunnel begins like a visit to the domain.
func (c *core) GenQuicSignature(ctx context.Context, in *gen.GenQuicSignatureRequest) (*gen.GenQuicSignatureResponse, error) {
	ctx, cancel := context.WithTimeout(ctx, amnezia.QUICSignatureTimeout)
	defer cancel()
	packets, err := amnezia.QUICSignature(ctx, in.GetDomain())
	if err != nil {
		return &gen.GenQuicSignatureResponse{Error: new(err.Error())}, nil
	}
	return &gen.GenQuicSignatureResponse{Packets: packets}, nil
}
