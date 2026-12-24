// FenOsa · 2026-12-23 · GPL-3.0

package warp

import (
	"encoding/base64"
	"encoding/hex"
	"testing"
)

// keyOf reads a private key as a profile stores it.
func keyOf(t *testing.T, text string) *wireGuardKey {
	t.Helper()
	raw, err := base64.StdEncoding.DecodeString(text)
	if err != nil || len(raw) != 32 {
		t.Fatalf("%q is no key: %v", text, err)
	}
	key, err := wireGuardKeyFrom([32]byte(raw))
	if err != nil {
		t.Fatal(err)
	}
	return key
}

// The two key pairs of RFC 7748, section 6.1.
func TestKnownKeys(t *testing.T) {
	for private, public := range map[string]string{
		"77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a": "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a",
		"5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb": "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f",
	} {
		raw, _ := hex.DecodeString(private)
		key, err := wireGuardKeyFrom([32]byte(raw))
		if err != nil {
			t.Fatal(err)
		}
		if got := hex.EncodeToString(key.public); got != public {
			t.Errorf("public key of %s: %s", private, got)
		}
	}
}

func TestNewKeys(t *testing.T) {
	seen := map[string]bool{}
	for range 200 {
		key, err := newWireGuardKey()
		if err != nil {
			t.Fatal(err)
		}
		if key.private[0]&7 != 0 || key.private[31]&0xc0 != 0x40 {
			t.Fatalf("bits not fixed: %x", key.private)
		}
		text := key.privateText()
		if again := keyOf(t, text); again.privateText() != text || again.publicText() != key.publicText() {
			t.Fatalf("%q read back as %q", text, again.privateText())
		}
		seen[text] = true
	}
	if len(seen) != 200 {
		t.Errorf("only %d different keys", len(seen))
	}
}
