// FenOsa · 2026-12-23 · GPL-3.0

package warp

import (
	"crypto/ecdh"
	"crypto/rand"
	"encoding/base64"

	E "github.com/sagernet/sing/common/exceptions"
)

// wireGuardKey is a private key of WireGuard, with the public key that belongs to it.
type wireGuardKey struct {
	private [32]byte
	public  []byte
}

func newWireGuardKey() (*wireGuardKey, error) {
	var random [32]byte
	if _, err := rand.Read(random[:]); err != nil {
		return nil, E.Cause(err, "make a WireGuard key")
	}
	return wireGuardKeyFrom(random)
}

// wireGuardKeyFrom fixes the bits that every X25519 key has fixed (RFC 7748, section 5). X25519 does so by itself, but
// other programs compare the text of keys and expect it to be done already.
func wireGuardKeyFrom(random [32]byte) (*wireGuardKey, error) {
	random[0] &^= 0b0000_0111
	random[31] = random[31]&0b0111_1111 | 0b0100_0000
	key, err := ecdh.X25519().NewPrivateKey(random[:])
	if err != nil {
		return nil, E.Cause(err, "make a WireGuard key")
	}
	return &wireGuardKey{private: random, public: key.PublicKey().Bytes()}, nil
}

func (k *wireGuardKey) privateText() string { return base64.StdEncoding.EncodeToString(k.private[:]) }
func (k *wireGuardKey) publicText() string  { return base64.StdEncoding.EncodeToString(k.public) }
