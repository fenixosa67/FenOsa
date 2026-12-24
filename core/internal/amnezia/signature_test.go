// FenOsa · 2026-12-23 · GPL-3.0

package amnezia

import (
	"context"
	"encoding/hex"
	"errors"
	"net"
	"strings"
	"testing"
	"time"
)

func TestAsciiHost(t *testing.T) {
	for input, want := range map[string]string{
		"example.org":                     "example.org",
		"  Example.ORG.  ":                "example.org",
		"example.org:8443":                "example.org",
		"https://www.example.org/a?b=c":   "www.example.org",
		"https://user:pw@example.org:1/a": "example.org",
		"пример.рф":                       "xn--e1afmkfd.xn--p1ai",
	} {
		if got, err := asciiHost(input); err != nil || got != want {
			t.Errorf("%q: %q %v, want %q", input, got, err, want)
		}
	}
	for input, want := range map[string]string{
		"":                 "missing domain",
		" . ":              "missing domain",
		":443":             "missing domain",
		"192.0.2.1":        "an IP address cannot be used",
		"192.0.2.1:443":    "an IP address cannot be used",
		"[2001:db8::1]":    "an IP address cannot be used",
		"[2001:db8::1]:44": "an IP address cannot be used",
		"a b.example":      "invalid domain",
	} {
		if got, err := asciiHost(input); err == nil || !strings.HasPrefix(err.Error(), want) {
			t.Errorf("%q: %q %v, want %q", input, got, err, want)
		}
	}
}

func TestQUICSignature(t *testing.T) {
	ctx, cancel := context.WithTimeout(context.Background(), QUICSignatureTimeout)
	defer cancel()
	tags, err := QUICSignature(ctx, "https://www.example.org/")
	if err != nil {
		t.Fatal(err)
	}
	if len(tags) == 0 || len(tags) > signatureSlots {
		t.Fatalf("%d packets", len(tags))
	}
	for i, tag := range tags {
		digits, found := strings.CutPrefix(strings.TrimSuffix(tag, ">"), "<b 0x")
		datagram, err := hex.DecodeString(digits)
		if !found || err != nil {
			t.Fatalf("packet %d is no <b> tag: %v", i, err)
		}
		// A long header with version 1, padded as RFC 9000 wants it.
		if datagram[0]&0xc0 != 0xc0 || !strings.HasPrefix(string(datagram[1:]), "\x00\x00\x00\x01") || len(datagram) < 1200 {
			t.Errorf("packet %d is no QUIC Initial: %d bytes, %x", i, len(datagram), datagram[:8])
		}
	}
}

func TestQUICSignatureCancelled(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	// The dial may see the end of ctx first and leave no packets behind.
	if tags, err := QUICSignature(ctx, "example.org"); err == nil {
		t.Errorf("%d packets", len(tags))
	}
}

func TestWaitForFlight(t *testing.T) {
	never := make(chan struct{})
	ended := make(chan struct{})
	close(ended)
	write := func(r *recorder, packets ...string) {
		for _, packet := range packets {
			_, _ = r.WriteTo([]byte(packet), nil)
		}
	}

	full := newRecorder(2)
	write(full, "a", "b", "c")
	if flight, err := waitForFlight(context.Background(), full, never); err != nil || len(flight) != 2 {
		t.Errorf("full: %q %v", flight, err)
	}

	quiet := newRecorder(5)
	write(quiet, "a")
	time.AfterFunc(quietAfterFlight/2, func() { write(quiet, "b") })
	start := time.Now()
	if flight, err := waitForFlight(context.Background(), quiet, never); err != nil || len(flight) != 2 || time.Since(start) < quietAfterFlight {
		t.Errorf("quiet: %q %v after %v", flight, err, time.Since(start))
	}

	if flight, err := waitForFlight(context.Background(), newRecorder(5), ended); err == nil {
		t.Errorf("no packets: %q", flight)
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if _, err := waitForFlight(ctx, newRecorder(5), never); !errors.Is(err, context.Canceled) {
		t.Errorf("cancelled: %v", err)
	}
}

func TestRecorderReadsEndWithADeadline(t *testing.T) {
	r := newRecorder(1)
	if err := r.SetDeadline(time.Time{}); err != nil {
		t.Fatal(err)
	}
	time.AfterFunc(10*time.Millisecond, func() { _ = r.SetReadDeadline(time.Now()) })
	if _, _, err := r.ReadFrom(nil); !errors.Is(err, net.ErrClosed) {
		t.Error(err)
	}
	if err := r.Close(); err != nil {
		t.Error(err)
	}
}
