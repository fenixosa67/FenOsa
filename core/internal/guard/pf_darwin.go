// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"io"
	"net"
	"net/netip"
	"os"
	"slices"
	"strings"
	"syscall"

	"FenOsaCore/internal/pfctl"
)

func newWall() (wall, error) {
	if !(mac{}).root() {
		return nil, fail(codePrivilege, "the kill switch needs the core to have root privileges")
	}
	return &pfWall{system: mac{}}, nil
}

// CleanupStale removes the rules of guards that were killed or that the power went out on. A guard that lives keeps its
// own.
func CleanupStale() { clearStale(mac{}, "") }

type mac struct{}

func (mac) root() bool { return os.Geteuid() == 0 }

func (mac) pfctl(stdin []byte, args ...string) (string, error) {
	output, err := pfctl.Run(stdin, args...)
	return output.Stdout, err
}

func (mac) enable() (pfctl.Reference, error) { return pfctl.Enable() }

func (mac) release(reference pfctl.Reference) error { return reference.Release() }

func (mac) flush(anchor string) error { return pfctl.FlushAnchor(anchor) }

func (mac) newID() (string, error) {
	var random [4]byte
	_, err := rand.Read(random[:])
	return hex.EncodeToString(random[:]), err
}

func (mac) tuns(prefixes []netip.Prefix) ([]string, error) {
	if len(prefixes) == 0 {
		return nil, nil
	}
	interfaces, err := net.Interfaces()
	if err != nil {
		return nil, err
	}
	var names []string
	for _, each := range interfaces {
		if !strings.HasPrefix(each.Name, "utun") || !interfaceName.MatchString(each.Name) {
			continue
		}
		addresses, err := each.Addrs()
		if err != nil {
			return nil, err
		}
		if hasAddressOf(addresses, prefixes) {
			names = append(names, each.Name)
		}
	}
	slices.Sort(names)
	return names, nil
}

func lockPath(id string) string { return "/var/run/fenosa-guard." + id + ".lock" }

func (mac) makeLock(id string) (pfLock, error) {
	return openLockFile(id, os.O_RDWR|os.O_CREATE|os.O_EXCL)
}

// openLock follows no link and does not wait on a pipe that someone put there.
func (mac) openLock(id string) (pfLock, error) {
	return openLockFile(id, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK)
}

func openLockFile(id string, flags int) (pfLock, error) {
	file, err := os.OpenFile(lockPath(id), flags, 0o600)
	if err != nil {
		return nil, err
	}
	return lockFile{file}, nil
}

type lockFile struct{ file *os.File }

func (l lockFile) name() string { return l.file.Name() }

func (l lockFile) take() error {
	err := syscall.Flock(int(l.file.Fd()), syscall.LOCK_EX|syscall.LOCK_NB)
	if errors.Is(err, syscall.EWOULDBLOCK) {
		return errLockHeld
	}
	return err
}

func (l lockFile) exists() bool {
	var facts syscall.Stat_t
	return syscall.Fstat(int(l.file.Fd()), &facts) == nil && facts.Nlink > 0
}

func (l lockFile) write(text string) error {
	_, err := l.file.WriteString(text)
	return err
}

func (l lockFile) read() string {
	content, _ := io.ReadAll(io.LimitReader(l.file, 128))
	return string(content)
}

func (l lockFile) remove() error { return os.Remove(l.file.Name()) }

func (l lockFile) close() { _ = l.file.Close() }
