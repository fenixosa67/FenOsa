// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"encoding/json"
	"net"
	"os"
	"strings"
	"syscall"

	"FenOsaCore/internal/pfctl"

	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/shell"
	"golang.org/x/sys/unix"
)

const (
	recordFolder = "/var/db/FenOsa"
	recordFile   = recordFolder + "/system-dns.json"
	lockFile     = recordFolder + "/system-dns.lock"
	// pf goes through the anchors by name, so the zeros put ours before Apple's.
	redirectAnchor = pfctl.RootAnchor + "/000.fenosa-dns"
)

// macOS is the real system.
type macOS struct{}

func (macOS) pid() int { return os.Getpid() }

// alive compares the names too: a record outlives a restart, and then its pid may belong to anything.
func (macOS) alive(pid int) bool {
	if pid <= 0 {
		return false
	}
	found, err := unix.SysctlKinfoProc("kern.proc.pid", pid)
	if err != nil || int(found.Proc.P_pid) != pid {
		return false
	}
	self, err := unix.SysctlKinfoProc("kern.proc.pid", os.Getpid())
	return err == nil && found.Proc.P_comm == self.Proc.P_comm
}

func (macOS) services() ([]service, error) {
	output, err := networksetup("-listnetworkserviceorder").ReadOutput()
	if err != nil {
		return nil, err
	}
	return parseServices(output), nil
}

func (macOS) servers(service string) ([]string, error) {
	output, err := networksetup("-getdnsservers", service).ReadOutput()
	if err != nil {
		return nil, err
	}
	return parseServers(service, output)
}

func (macOS) setServers(service string, servers []string) error {
	return finish(networksetup(setServersArguments(service, servers)...))
}

// networksetup looks at the real user and may refuse one who is no administrator. In a setuid core the real user is
// not root, so root has to be set for both.
func networksetup(arguments ...string) *shell.Shell {
	command := shell.Exec("/usr/sbin/networksetup", arguments...)
	command.SysProcAttr = &syscall.SysProcAttr{Credential: &syscall.Credential{Uid: 0, Gid: 0}}
	return command
}

func (macOS) hasAlias() bool {
	loopback, err := net.InterfaceByName("lo0")
	if err != nil {
		return false
	}
	addresses, err := loopback.Addrs()
	if err != nil {
		return false
	}
	for _, address := range addresses {
		if network, ok := address.(*net.IPNet); ok && network.IP.String() == Address {
			return true
		}
	}
	return false
}

func (macOS) addAlias() error {
	return finish(shell.Exec("/sbin/ifconfig", "lo0", "alias", Address, "netmask", "255.255.255.255"))
}

func (macOS) removeAlias() error {
	return finish(shell.Exec("/sbin/ifconfig", "lo0", "-alias", Address))
}

// finish runs a command and adds what it printed to its error.
func finish(command *shell.Shell) error {
	output, err := command.Read()
	if err == nil {
		return nil
	}
	if output = strings.TrimSpace(output); output != "" {
		return E.Cause(err, output)
	}
	return err
}

func (macOS) enableFilter() (pfctl.Reference, error) { return pfctl.Enable() }

func (macOS) releaseFilter(ref pfctl.Reference) error { return ref.Release() }

func (macOS) filterEnabled() (bool, error) {
	info, err := pfctl.Run(nil, "-s", "info")
	return strings.Contains(info.Stdout, "Status: Enabled"), err
}

func (macOS) loadRedirect(port uint16) error {
	_, err := pfctl.Run([]byte(redirectRule(port)), "-a", redirectAnchor, "-f", "-")
	return err
}

func (macOS) redirectLoaded() (bool, error) {
	rules, err := pfctl.Run(nil, "-a", redirectAnchor, "-s", "nat")
	return strings.TrimSpace(rules.Stdout) != "", err
}

func (macOS) flushRedirect() error { return pfctl.FlushAnchor(redirectAnchor) }

func (macOS) exclusively(work func() error) error {
	if err := os.MkdirAll(recordFolder, 0o700); err != nil {
		return err
	}
	lock, err := os.OpenFile(lockFile, os.O_CREATE|os.O_RDWR, 0o600)
	if err != nil {
		return err
	}
	defer lock.Close()
	if err = unix.Flock(int(lock.Fd()), unix.LOCK_EX); err != nil {
		return err
	}
	defer unix.Flock(int(lock.Fd()), unix.LOCK_UN)
	return work()
}

func (macOS) readRecord() (record, error) {
	var stored record
	text, err := os.ReadFile(recordFile)
	if err != nil {
		return stored, err
	}
	return stored, json.Unmarshal(text, &stored)
}

// writeRecord never leaves half a file behind.
func (macOS) writeRecord(r record) error {
	text, err := json.Marshal(r)
	if err != nil {
		return err
	}
	const fresh = recordFile + ".tmp"
	if err = os.WriteFile(fresh, text, 0o600); err != nil {
		return err
	}
	return os.Rename(fresh, recordFile)
}

func (macOS) removeRecord() error { return os.Remove(recordFile) }
