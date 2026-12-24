// FenOsa · 2026-12-23 · GPL-3.0

package xray

import (
	"context"
	"errors"
	"fmt"
	"net"
	"strconv"
	"syscall"
)

// Windows reports a taken port with a number of its own, which the syscall package does not know as EADDRINUSE.
const wsaAddressInUse = syscall.Errno(10048)

func isPortTaken(err error) bool {
	return errors.Is(err, syscall.EADDRINUSE) || errors.Is(err, wsaAddressInUse)
}

// address is where an inbound listens.
type address struct {
	host string
	port int
}

func (a address) String() string {
	return net.JoinHostPort(a.host, strconv.Itoa(a.port))
}

type listeners []net.Listener

func (l listeners) close() {
	for _, listener := range l {
		_ = listener.Close()
	}
}

func listenOn(addresses []address) (listeners, error) {
	var opened listeners
	for _, a := range addresses {
		listener, err := net.Listen("tcp", a.String())
		if err != nil {
			opened.close()
			return nil, fmt.Errorf("xray gate: cannot take over %s: %w", a, err)
		}
		opened = append(opened, listener)
	}
	return opened, nil
}

// reserve finds a free port on the host of every address. All of them stay open until the caller closes them:
// the system would hand out a port that was closed at once a second time.
func reserve(addresses []address) (listeners, []address, error) {
	var opened listeners
	free := make([]address, 0, len(addresses))
	for _, a := range addresses {
		listener, err := reservation.Listen(context.Background(), "tcp", address{a.host, 0}.String())
		if err != nil {
			opened.close()
			return nil, nil, fmt.Errorf("xray gate: no free port on %s: %w", a.host, err)
		}
		opened = append(opened, listener)
		free = append(free, address{a.host, listener.Addr().(*net.TCPAddr).Port})
	}
	return opened, free, nil
}
