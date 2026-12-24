// FenOsa · 2026-12-23 · GPL-3.0

// Package warp registers a device with Cloudflare WARP, for a WireGuard or a MASQUE tunnel.
package warp

import (
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"encoding/base64"
	"encoding/hex"
	"encoding/pem"
	"time"

	E "github.com/sagernet/sing/common/exceptions"
)

// Tunnel types, named as the API names them.
const (
	TunnelWireGuard = "wireguard"
	TunnelMASQUE    = "masque"
)

const (
	defaultWireGuardEndpoint = "engage.cloudflareclient.com:2408"
	// Not the address that the API gives, 162.159.198.1: over TCP that one is an ordinary web edge, and MASQUE over
	// HTTP/2 could never work with it.
	masqueEndpoint = "162.159.198.2:443"

	tosTimeLayout = "2006-01-02T15:04:05.000-07:00"
)

// Identity is a registered device with all that a profile needs to use it.
type Identity struct {
	DeviceID      string
	Token         string
	License       string
	IPv4          string
	IPv6          string
	PrivateKey    string
	PeerPublicKey string
	Endpoint      string
	// WireGuard only.
	Reserved []byte
}

// Register makes a new device through the first of apiHosts that works, or of Cloudflare's own hosts when none are given.
// dial replaces the plain dialer unless it is nil.
func Register(ctx context.Context, tunnelType string, proxy string, apiHosts []string, fragment TLSFragmentOptions, dial DialFunc) (*Identity, error) {
	if tunnelType != TunnelWireGuard && tunnelType != TunnelMASQUE {
		return nil, E.New("unknown tunnel type: ", tunnelType)
	}
	cloudflare, err := newAPI(proxy, fragment, dial)
	if err != nil {
		return nil, err
	}
	defer cloudflare.close()

	key, err := newWireGuardKey()
	if err != nil {
		return nil, err
	}
	request, err := describeDevice(key)
	if err != nil {
		return nil, err
	}
	host, registered, err := cloudflare.register(ctx, hostList(apiHosts), request)
	if err != nil {
		return nil, E.Cause(err, "register device")
	}
	if registered.ID == "" || registered.Token == "" {
		return nil, E.New("register device: missing id or token in response")
	}

	var identity *Identity
	if tunnelType == TunnelMASQUE {
		identity, err = masqueIdentity(ctx, cloudflare, host, registered)
	} else {
		identity, err = wireGuardIdentity(registered, key)
	}
	if err != nil {
		return nil, err
	}
	identity.DeviceID = registered.ID
	identity.Token = registered.Token
	identity.License = registered.Account.License
	return identity, nil
}

// describeDevice poses as a PC. Every device starts with a WireGuard key, also one that will use MASQUE.
func describeDevice(key *wireGuardKey) (newDevice, error) {
	serial := make([]byte, 8)
	if _, err := rand.Read(serial); err != nil {
		return newDevice{}, err
	}
	return newDevice{
		Key:          key.publicText(),
		TOS:          time.Now().Format(tosTimeLayout),
		Model:        "PC",
		SerialNumber: hex.EncodeToString(serial),
		KeyType:      "curve25519",
		TunnelType:   TunnelWireGuard,
		Locale:       "en_US",
	}, nil
}

func wireGuardIdentity(registered *device, key *wireGuardKey) (*Identity, error) {
	identity, err := tunnelOf(registered)
	if err != nil {
		return nil, err
	}
	identity.Reserved, err = base64.StdEncoding.DecodeString(registered.Config.ClientID)
	if err != nil {
		return nil, E.Cause(err, "decode client_id")
	}
	identity.PrivateKey = key.privateText()
	if identity.Endpoint == "" {
		identity.Endpoint = defaultWireGuardEndpoint
	}
	return identity, nil
}

// masqueIdentity moves the new device from its WireGuard key to an ECDSA one.
func masqueIdentity(ctx context.Context, cloudflare *api, host string, registered *device) (*Identity, error) {
	private, public, err := newECDSAKey()
	if err != nil {
		return nil, err
	}
	enrolled, err := cloudflare.changeKey(ctx, host, registered, newKey{
		Key:        public,
		KeyType:    "secp256r1",
		TunnelType: TunnelMASQUE,
	})
	if err != nil {
		return nil, E.Cause(err, "enroll MASQUE key")
	}
	identity, err := tunnelOf(enrolled)
	if err != nil {
		return nil, err
	}
	identity.PeerPublicKey, err = ecdsaKeyFromPEM(identity.PeerPublicKey)
	if err != nil {
		return nil, err
	}
	identity.PrivateKey = private
	identity.Endpoint = masqueEndpoint
	return identity, nil
}

// tunnelOf takes the addresses and the first peer out of an answer, as they were sent.
func tunnelOf(answer *device) (*Identity, error) {
	addresses := answer.Config.Interface.Addresses
	if addresses.V4 == "" && addresses.V6 == "" {
		return nil, E.New("invalid response: missing interface addresses")
	}
	if len(answer.Config.Peers) == 0 || answer.Config.Peers[0].PublicKey == "" {
		return nil, E.New("invalid response: missing peer public key")
	}
	peer := answer.Config.Peers[0]
	return &Identity{
		IPv4:          addresses.V4,
		IPv6:          addresses.V6,
		PeerPublicKey: peer.PublicKey,
		Endpoint:      peer.Endpoint.Host,
	}, nil
}

// newECDSAKey returns both halves as base64 of their DER form.
func newECDSAKey() (private, public string, err error) {
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return "", "", err
	}
	privateDER, err := x509.MarshalECPrivateKey(key)
	if err != nil {
		return "", "", err
	}
	publicDER, err := x509.MarshalPKIXPublicKey(&key.PublicKey)
	if err != nil {
		return "", "", err
	}
	return base64.StdEncoding.EncodeToString(privateDER), base64.StdEncoding.EncodeToString(publicDER), nil
}

func ecdsaKeyFromPEM(text string) (string, error) {
	block, _ := pem.Decode([]byte(text))
	if block == nil {
		return "", E.New("invalid response: peer public key is not PEM")
	}
	key, err := x509.ParsePKIXPublicKey(block.Bytes)
	if err != nil {
		return "", E.Cause(err, "parse peer public key")
	}
	if _, ok := key.(*ecdsa.PublicKey); !ok {
		return "", E.New("invalid response: peer public key is not ECDSA")
	}
	return base64.StdEncoding.EncodeToString(block.Bytes), nil
}
