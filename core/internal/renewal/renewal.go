// FenOsa · 2026-12-25 · GPL-3.0

// Package renewal lets a core that already has administrator rights hand them on to the core of a new version, so that
// the user is not asked again after each update. The folder of the program belongs to the user, and every program of
// theirs can write there. So the rights go only to files that the release signed: each release brings a list of the
// core's files with their sums, and a signature made with the key of the Android version.
package renewal

import (
	"bytes"
	"crypto"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/x509"
	_ "embed"
	"encoding/base64"
	"encoding/hex"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"os"
	"runtime"
	"strconv"
	"strings"
)

// Version is that of Feno. The build sets it; without it a core renews nothing.
var Version string

//go:embed release.pub
var releaseKey []byte

const (
	// title is the first line of a list, so that nothing else that this key has signed can be taken for one.
	title       = "Feno core 1"
	largestList = 16 << 10
	largestFile = 512 << 20
)

// release is what a list says.
type release struct {
	version string
	system  string
	sums    map[string][sha256.Size]byte // by the name of the file
}

// readRelease returns the list only if it is signed, made for this system and not older than this core. An old release
// may have a fault that a new one has closed.
func readRelease(path string) (*release, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	text, err := io.ReadAll(io.LimitReader(file, largestList))
	if err != nil {
		return nil, err
	}
	return verified(text, releaseKey, Version, runtime.GOOS+"-"+runtime.GOARCH)
}

func verified(text, key []byte, own, system string) (*release, error) {
	const mark = "\nsignature "
	at := bytes.LastIndex(text, []byte(mark))
	if at < 0 {
		return nil, errors.New("the list has no signature")
	}
	list := text[:at+1]
	signature, err := base64.StdEncoding.DecodeString(strings.TrimSpace(string(text[at+len(mark):])))
	if err != nil {
		return nil, fmt.Errorf("read the signature: %w", err)
	}
	if err = checkSignature(list, signature, key); err != nil {
		return nil, err
	}
	r, err := parse(string(list))
	if err != nil {
		return nil, err
	}
	if r.system != system {
		return nil, fmt.Errorf("the list is for %s, not for %s", r.system, system)
	}
	older, err := isOlder(r.version, own)
	if err != nil {
		return nil, err
	}
	if older {
		return nil, fmt.Errorf("version %s is older than %s", r.version, own)
	}
	return r, nil
}

func checkSignature(list, signature, key []byte) error {
	block, _ := pem.Decode(key)
	if block == nil {
		return errors.New("the key of the releases cannot be read")
	}
	parsed, err := x509.ParsePKIXPublicKey(block.Bytes)
	if err != nil {
		return err
	}
	public, isRSA := parsed.(*rsa.PublicKey)
	if !isRSA {
		return errors.New("the key of the releases is of another kind")
	}
	sum := sha256.Sum256(list)
	if err = rsa.VerifyPKCS1v15(public, crypto.SHA256, sum[:], signature); err != nil {
		return errors.New("the signature is not that of a release")
	}
	return nil
}

func parse(list string) (*release, error) {
	lines := strings.Split(strings.TrimSuffix(list, "\n"), "\n")
	if lines[0] != title {
		return nil, errors.New("this is no list of the core's files")
	}
	r := &release{sums: make(map[string][sha256.Size]byte)}
	for _, line := range lines[1:] {
		word, rest, _ := strings.Cut(line, " ")
		switch word {
		case "version":
			r.version = rest
		case "system":
			r.system = rest
		case "file":
			text, name, _ := strings.Cut(rest, " ")
			sum, err := hex.DecodeString(text)
			if err != nil || len(sum) != sha256.Size || name == "" {
				return nil, fmt.Errorf("bad line %q", line)
			}
			r.sums[name] = [sha256.Size]byte(sum)
		}
	}
	return r, nil
}

func isOlder(version, than string) (bool, error) {
	left, err := numbers(version)
	if err != nil {
		return false, err
	}
	right, err := numbers(than)
	if err != nil {
		return false, err
	}
	for i := range left {
		if left[i] != right[i] {
			return left[i] < right[i], nil
		}
	}
	return false, nil
}

func numbers(version string) (parts [3]int, err error) {
	fields := strings.Split(strings.TrimPrefix(version, "v"), ".")
	if len(fields) != len(parts) {
		return parts, fmt.Errorf("unknown version %q", version)
	}
	for i, field := range fields {
		if parts[i], err = strconv.Atoi(field); err != nil || parts[i] < 0 {
			return parts, fmt.Errorf("unknown version %q", version)
		}
	}
	return parts, nil
}

// copyVerified writes the file only as far as it is needed to know its sum. The caller must not use what was written
// when there is an error: the source may change at any moment, so only the copy counts.
func copyVerified(to io.Writer, from io.Reader, want [sha256.Size]byte) error {
	sum := sha256.New()
	written, err := io.Copy(io.MultiWriter(to, sum), io.LimitReader(from, largestFile+1))
	if err != nil {
		return err
	}
	if written > largestFile || [sha256.Size]byte(sum.Sum(nil)) != want {
		return errors.New("the file is not the one of the release")
	}
	return nil
}
