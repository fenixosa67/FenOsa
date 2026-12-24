// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"FenOsaCore/internal/capcheck"
	"FenOsaCore/internal/usertoken"
)

// ownRights: on Windows an administrator may do both, and nobody else either of them.
func ownRights() (mayTun bool, rights capcheck.Rights) {
	elevated := usertoken.Elevated()
	rights.KillSwitch = &elevated
	if !elevated {
		rights.Detail = "the core is not running as administrator"
	}
	return elevated, rights
}
