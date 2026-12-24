// FenOsa · 2026-12-23 · GPL-3.0

//go:build unix

package guard

import (
	"os"
	"syscall"
)

const identityVariable = "FENOSA_GUARD"

// IdentityEnabled tells whether the window asked this core to mark its sockets.
func IdentityEnabled() bool { return os.Getenv(identityVariable) == "1" }

// ApplyIdentity has to come before the first socket: the kernel marks a socket once, with the group that opens it.
func ApplyIdentity() error {
	if !IdentityEnabled() || os.Geteuid() != 0 {
		return nil
	}
	return syscall.Setegid(GID)
}
