// FenOsa · 2026-12-23 · GPL-3.0

// Package amnezia makes the signature packets that AmneziaWG sends ahead of its handshake.
package amnezia

import (
	"context"
	"crypto/tls"
	"encoding/hex"
	"net"
	"net/url"
	"strings"
	"time"

	"github.com/sagernet/quic-go"
	E "github.com/sagernet/sing/common/exceptions"
	"golang.org/x/net/idna"
)

const (
	// QUICSignatureTimeout is what callers should allow QUICSignature. It works offline and needs far less.
	QUICSignatureTimeout = 5 * time.Second

	// AmneziaWG has five slots, I1 to I5.
	signatureSlots = 5
	// The first flight is written in one go, and QUIC repeats it only after about 300 ms.
	quietAfterFlight = 100 * time.Millisecond
)

// From the range for documentation; nothing is ever sent to it.
var nowhere = &net.UDPAddr{IP: net.IPv4(192, 0, 2, 1), Port: 443}

// QUICSignature returns the datagrams with which Chrome would open an HTTP/3 connection to serverName, each as an
// AmneziaWG <b 0x…> tag. The datagrams are recorded, not sent.
func QUICSignature(ctx context.Context, serverName string) ([]string, error) {
	name, err := asciiHost(serverName)
	if err != nil {
		return nil, err
	}
	flight, err := recordFlight(ctx, name)
	if err != nil {
		return nil, err
	}
	tags := make([]string, len(flight))
	for i, datagram := range flight {
		tags[i] = "<b 0x" + hex.EncodeToString(datagram) + ">"
	}
	return tags, nil
}

func recordFlight(ctx context.Context, serverName string) ([][]byte, error) {
	socket := newRecorder(signatureSlots)
	dialCtx, stopDial := context.WithCancel(ctx)
	dialed := make(chan struct{})
	go func() {
		defer close(dialed)
		dialChrome(dialCtx, socket, serverName)
	}()
	defer func() {
		stopDial()
		socket.Close()
		<-dialed
	}()
	return waitForFlight(ctx, socket, dialed)
}

func dialChrome(ctx context.Context, socket net.PacketConn, serverName string) {
	tlsConfig := &tls.Config{ServerName: serverName, NextProtos: []string{"h3"}}
	conn, _ := quic.Dial(ctx, socket, nowhere, tlsConfig, &quic.Config{ChromeParrot: true})
	if conn != nil {
		_ = conn.CloseWithError(0, "")
	}
}

// waitForFlight returns once the slots are full, no datagram came for a while, or the dial has ended.
func waitForFlight(ctx context.Context, socket *recorder, dialed <-chan struct{}) ([][]byte, error) {
	var quiet <-chan time.Time
	for {
		select {
		case <-socket.full:
			return socket.recorded(), nil
		case <-socket.written:
			quiet = time.After(quietAfterFlight)
		case <-quiet:
			return socket.recorded(), nil
		case <-dialed:
			if flight := socket.recorded(); len(flight) > 0 {
				return flight, nil
			}
			return nil, E.New("QUIC handshake produced no packets")
		case <-ctx.Done():
			return nil, ctx.Err()
		}
	}
}

// asciiHost accepts a domain, a host:port pair or a whole URL.
func asciiHost(input string) (string, error) {
	host := strings.TrimSpace(input)
	if link, err := url.Parse(host); err == nil && link.Host != "" {
		host = link.Hostname()
	} else if name, _, err := net.SplitHostPort(host); err == nil {
		host = name
	}
	host = strings.TrimSuffix(host, ".")
	if host == "" {
		return "", E.New("missing domain")
	}
	if net.ParseIP(strings.Trim(host, "[]")) != nil {
		return "", E.New("an IP address cannot be used: browsers send no SNI for it")
	}
	ascii, err := idna.Lookup.ToASCII(host)
	if err != nil {
		return "", E.Cause(err, "invalid domain")
	}
	return ascii, nil
}
