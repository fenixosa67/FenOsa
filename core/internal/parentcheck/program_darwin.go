// FenOsa · 2026-12-23 · GPL-3.0

package parentcheck

import (
	"fmt"

	"FenOsaCore/internal/proclist"
)

func programOf(pid int) (string, error) {
	path := proclist.ProgramPath(uint32(pid))
	if path == "" {
		return "", fmt.Errorf("the program of process %d cannot be read", pid)
	}
	return resolved(path), nil
}
