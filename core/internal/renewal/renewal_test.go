// FenOsa · 2026-12-25 · GPL-3.0

package renewal

import (
	"crypto"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/x509"
	"encoding/base64"
	"encoding/pem"
	"fmt"
	"strings"
	"testing"
)

func newKey(t *testing.T) (*rsa.PrivateKey, []byte) {
	t.Helper()
	key, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		t.Fatal(err)
	}
	public, err := x509.MarshalPKIXPublicKey(&key.PublicKey)
	if err != nil {
		t.Fatal(err)
	}
	return key, pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: public})
}

func signed(t *testing.T, key *rsa.PrivateKey, list string) string {
	t.Helper()
	sum := sha256.Sum256([]byte(list))
	signature, err := rsa.SignPKCS1v15(rand.Reader, key, crypto.SHA256, sum[:])
	if err != nil {
		t.Fatal(err)
	}
	return list + "signature " + base64.StdEncoding.EncodeToString(signature) + "\n"
}

func listOf(version, system string, files map[string]string) string {
	list := "Feno core 1\nversion " + version + "\nsystem " + system + "\n"
	for name, content := range files {
		list += fmt.Sprintf("file %x %s\n", sha256.Sum256([]byte(content)), name)
	}
	return list
}

func TestOnlyASignedNewerReleaseForThisSystemCounts(t *testing.T) {
	key, public := newKey(t)
	stranger, _ := newKey(t)
	files := map[string]string{"FenoCore": "new"}
	good := signed(t, key, listOf("1.2.0", "test-cpu", files))
	tests := []struct {
		name, text, own string
		want            bool
	}{
		{"a newer release", good, "1.1.9", true},
		{"the same release", good, "1.2.0", true},
		{"with the letter of a tag", good, "v1.1.10", true},
		{"an older release", good, "1.10.0", false},
		{"a core without a version", good, "", false},
		{"signed by somebody else", signed(t, stranger, listOf("1.2.0", "test-cpu", files)), "1.1.0", false},
		{"for another system", signed(t, key, listOf("1.2.0", "other-cpu", files)), "1.1.0", false},
		{"another version written in", strings.Replace(good, "1.2.0", "1.3.0", 1), "1.1.0", false},
		{"a line put in", strings.Replace(good, "signature ", "file "+strings.Repeat("0", 64)+" FenoCore\nsignature ", 1), "1.1.0", false},
		{"no signature", listOf("1.2.0", "test-cpu", files), "1.1.0", false},
		{"signed, but something else", signed(t, key, "Name: x\nversion 1.2.0\nsystem test-cpu\n"), "1.1.0", false},
		{"nothing", "", "1.1.0", false},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			r, err := verified([]byte(test.text), public, test.own, "test-cpu")
			if (err == nil) != test.want {
				t.Fatalf("accepted: %v, want %v (%v)", err == nil, test.want, err)
			}
			if test.want && r.sums["FenoCore"] != sha256.Sum256([]byte("new")) {
				t.Errorf("sums: %x", r.sums)
			}
		})
	}
}

func TestTheKeyOfTheReleasesCanBeRead(t *testing.T) {
	if err := checkSignature([]byte("list"), make([]byte, 512), releaseKey); err == nil || !strings.HasPrefix(err.Error(), "the signature") {
		t.Errorf("unexpected: %v", err)
	}
}
