// FenOsa · 2026-12-23 · GPL-3.0

// Package netmon watches the computer's network for as long as the core lives, whether a box runs or not.
package netmon

import (
	"errors"
	"fmt"
	"sync"

	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
	"github.com/sagernet/sing/common/logger"
)

// watch is what the accessors read. Both fields stay nil when the system gives us no monitor.
type watch struct {
	monitor tun.DefaultInterfaceMonitor
	finder  control.InterfaceFinder
}

var (
	once    sync.Once
	current watch
)

// Start must return before anything calls the accessors: they read without a lock.
func Start() {
	once.Do(func() {
		if err := current.launch(); err != nil {
			fmt.Println(err)
		}
	})
}

// launch publishes the monitor before it is started, so a monitor that fails to start still answers "no interface".
func (w *watch) launch() error {
	silent := logger.NOP()
	updates, err := tun.NewNetworkUpdateMonitor(silent)
	if err != nil {
		return errors.New("Could not create NetworkUpdateMonitor")
	}
	finder := control.NewDefaultInterfaceFinder()
	options := tun.DefaultInterfaceMonitorOptions{InterfaceFinder: finder}
	monitor, err := tun.NewDefaultInterfaceMonitor(updates, silent, options)
	if err != nil {
		return errors.New("Could not create DefaultInterfaceMonitor")
	}
	w.monitor, w.finder = monitor, finder
	if updates.Start() != nil {
		return errors.New("Could not start updMonitor")
	}
	if monitor.Start() != nil {
		return errors.New("Could not start monitor")
	}
	return nil
}

// Monitor is nil when there is none.
func Monitor() tun.DefaultInterfaceMonitor { return current.monitor }

// DefaultInterface is the interface traffic leaves by, never a Tun or the loopback; nil when there is none.
func DefaultInterface() *control.Interface {
	if current.monitor == nil {
		return nil
	}
	return current.monitor.DefaultInterface()
}
