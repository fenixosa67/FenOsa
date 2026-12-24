// FenOsa · 2026-12-23 · GPL-3.0

//go:build unix

package process

import (
	"errors"
	"os"
	"os/user"
	"strconv"
	"syscall"

	"FenOsaCore/internal/guard"
)

// launch drops root in the child, between fork and exec. In a setuid core the real ids are still those of the user.
func launch(command Command) (child, error) {
	cmd := prepare(command)
	if os.Geteuid() != 0 {
		return start(cmd)
	}
	uid, gid := os.Getuid(), os.Getgid()
	if uid == 0 {
		return nil, errors.New("refusing to start extra process as root: no unprivileged user to drop to")
	}
	var memberOf []string
	if owner, err := user.LookupId(strconv.Itoa(uid)); err == nil {
		memberOf, _ = owner.GroupIds()
		cmd.Env = forUser(cmd.Env, owner.HomeDir, owner.Username)
	}
	runAs := accountOf(uid, gid, memberOf, guardGroup())
	cmd.SysProcAttr = &syscall.SysProcAttr{
		Credential: &syscall.Credential{Uid: runAs.uid, Gid: runAs.gid, Groups: runAs.groups},
	}
	return start(cmd)
}

func guardGroup() *uint32 {
	if !guard.IdentityEnabled() {
		return nil
	}
	group := uint32(guard.GID)
	return &group
}
