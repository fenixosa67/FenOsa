// FenOsa · 2026-12-26 · GPL-3.0

package mobile

import (
	"context"
	"net"
	"runtime"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-tun"
	N "github.com/sagernet/sing/common/network"
)

// needsPlain is true where the stack of the tunnel must not join a connection with its socket by itself. It uses the system call sendmsg for
// that, which x86 with 32 bits has only since Linux 4.3. On tablets with Android 5 to 7 all but the first piece of data ended the connection
// with "function not implemented". The usual copying goes through calls that every kernel has.
const needsPlain = runtime.GOARCH == "386"

// plainTracker makes every TCP connection a plain one.
type plainTracker struct{}

func (plainTracker) RoutedConnection(_ context.Context, conn net.Conn, _ adapter.InboundContext, _ adapter.Rule, _ adapter.Outbound) net.Conn {
	return plainConn{conn}
}

func (plainTracker) RoutedPacketConnection(_ context.Context, conn N.PacketConn, _ adapter.InboundContext, _ adapter.Rule, _ adapter.Outbound) N.PacketConn {
	return conn
}

func (plainTracker) RoutedFlow(context.Context, adapter.InboundContext, adapter.Rule, adapter.Outbound) tun.FlowTracker {
	return nil
}

// plainConn still shows what is below it, which has to hear whether the server has answered, but nobody may read or write past it.
type plainConn struct{ net.Conn }

func (c plainConn) Upstream() any           { return c.Conn }
func (c plainConn) ReaderReplaceable() bool { return false }
func (c plainConn) WriterReplaceable() bool { return false }
