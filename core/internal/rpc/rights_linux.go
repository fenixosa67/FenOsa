// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"os"

	"FenOsaCore/internal/capcheck"
)

func ownRights() (mayTun bool, rights capcheck.Rights) {
	return os.Geteuid() == 0 || capcheck.HoldsTunSet(), capcheck.Current()
}
