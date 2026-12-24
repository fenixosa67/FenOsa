// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"bytes"
	"context"
	"crypto/rand"
	"errors"
	"fmt"
	"net"
	"net/netip"
	"strconv"
	"time"

	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
)

// sharing listens the way sing-box does with reuse_addr, so what works here will work there.
var sharing = net.ListenConfig{Control: control.ReuseAddr()}

func (macOS) canListen() error {
	where := net.JoinHostPort(Address, "53")
	packets, err := sharing.ListenPacket(context.Background(), "udp4", where)
	if err != nil {
		return E.Cause(err, "listen on ", where)
	}
	packets.Close()
	listener, err := sharing.Listen(context.Background(), "tcp4", where)
	if err != nil {
		return E.Cause(err, "listen on ", where)
	}
	return listener.Close()
}

// echo is the place where the redirect shall lead to.
type echo struct{ *net.UDPConn }

// reserve lets the system choose a port for UDP, and tries whether it is free for TCP too.
func (macOS) reserve() (target, error) {
	for range 8 {
		packets, err := sharing.ListenPacket(context.Background(), "udp4", net.JoinHostPort(Address, "0"))
		if err != nil {
			return nil, E.Cause(err, "listen on ", Address)
		}
		place := echo{packets.(*net.UDPConn)}
		where := net.JoinHostPort(Address, strconv.Itoa(int(place.port())))
		listener, err := sharing.Listen(context.Background(), "tcp4", where)
		if err == nil {
			listener.Close()
			return place, nil
		}
		place.close()
	}
	return nil, fmt.Errorf("no port on %s is free for both UDP and TCP", Address)
}

func (e echo) port() uint16 { return uint16(e.LocalAddr().(*net.UDPAddr).Port) }

func (e echo) close() { _ = e.Close() }

// check notices a pf.conf that leaves lo0 out or does not evaluate our anchor.
func (e echo) check() error {
	client, err := net.DialUDP("udp4", nil, net.UDPAddrFromAddrPort(netip.AddrPortFrom(netip.MustParseAddr(Address), 53)))
	if err != nil {
		return err
	}
	defer client.Close()
	deadline := time.Now().Add(time.Second)
	_ = client.SetDeadline(deadline)
	_ = e.SetDeadline(deadline)

	question := make([]byte, 16)
	_, _ = rand.Read(question)
	buffer := make([]byte, 64)
	if _, err = client.Write(question); err != nil {
		return E.Cause(err, "check the pf redirect")
	}
	size, from, err := e.ReadFromUDPAddrPort(buffer)
	if err != nil || !bytes.Equal(buffer[:size], question) {
		return errors.New("pf did not redirect " + Address + ":53")
	}
	if _, err = e.WriteToUDPAddrPort(question, from); err != nil {
		return E.Cause(err, "check the pf redirect")
	}
	// The client accepts answers from port 53 only, so this works only if pf put the old port back.
	size, err = client.Read(buffer)
	if err != nil || !bytes.Equal(buffer[:size], question) {
		return errors.New("pf did not translate replies from " + Address + ":53 back")
	}
	return nil
}
