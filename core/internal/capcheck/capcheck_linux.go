// FenOsa · 2026-12-23 · GPL-3.0

package capcheck

import (
	"errors"
	"fmt"
	"os"

	"github.com/sagernet/nftables"
	"golang.org/x/sys/unix"
)

// Current looks at the running core.
func Current() Rights {
	facts := linuxFacts{tunErr: tryTunDevice(), root: os.Geteuid() == 0}
	facts.netAdmin, facts.capsErr = HoldsNetAdmin()
	return facts.rights()
}

// tryTunDevice only opens the device. No interface comes into being without TUNSETIFF, but a missing module and a
// container that forbids the device both show up here.
func tryTunDevice() error {
	fd, err := unix.Open(tunDevice, unix.O_RDWR|unix.O_CLOEXEC, 0)
	for errors.Is(err, unix.EINTR) {
		fd, err = unix.Open(tunDevice, unix.O_RDWR|unix.O_CLOEXEC, 0)
	}
	if err == nil {
		_ = unix.Close(fd)
	}
	return err
}

// tunSet is what a box with a Tun uses as a normal user: the network and its rules, raw sockets, ports below 1024, and
// looking up which program owns a connection. With only a part of it the Tun would open and something later would fail.
var tunSet = []uint{
	unix.CAP_NET_ADMIN,
	unix.CAP_NET_RAW,
	unix.CAP_NET_BIND_SERVICE,
	unix.CAP_SYS_PTRACE,
	unix.CAP_DAC_READ_SEARCH,
}

// HoldsTunSet tells whether the core may run a box with a Tun although it is not root.
func HoldsTunSet() bool {
	held, err := holds(tunSet...)
	return err == nil && held
}

// HoldsNetAdmin tells whether the core has the capability to change the network. A core without root may have it.
func HoldsNetAdmin() (bool, error) { return holds(unix.CAP_NET_ADMIN) }

// holds looks at the capabilities that are in effect, and wants all of the wanted ones.
func holds(wanted ...uint) (bool, error) {
	var sets [2]unix.CapUserData
	header := unix.CapUserHeader{Version: unix.LINUX_CAPABILITY_VERSION_3}
	if err := unix.Capget(&header, &sets[0]); err != nil {
		return false, err
	}
	effective := uint64(sets[1].Effective)<<32 | uint64(sets[0].Effective)
	return containsAll(effective, wanted), nil
}

// nftablesUsable answers nil when the kernel refused to talk to us: without the right to ask, a refusal says nothing
// about nftables itself.
func nftablesUsable() (*bool, string) {
	err := listTables()
	if err == nil {
		return known(true), ""
	}
	problem := fmt.Sprintf("list the nftables tables: %v", err)
	if errors.Is(err, unix.EPERM) || errors.Is(err, unix.EACCES) {
		return nil, problem
	}
	return known(false), problem
}

func listTables() error {
	conn, err := nftables.New()
	if err != nil {
		return err
	}
	_, err = conn.ListTablesOfFamily(nftables.TableFamilyINet)
	return err
}
