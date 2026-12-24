// FenOsa · 2026-12-23 · GPL-3.0

package parentcheck

import (
	"fmt"
	"os"
	"strings"
)

func programOf(pid int) (string, error) {
	path, err := os.Readlink(fmt.Sprintf("/proc/%d/exe", pid))
	if err != nil {
		return "", err
	}
	// The kernel adds this once an update has replaced the file while FenOsa still runs.
	return resolved(strings.TrimSuffix(path, " (deleted)")), nil
}
