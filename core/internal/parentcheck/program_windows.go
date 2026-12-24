// FenOsa · 2026-12-23 · GPL-3.0

package parentcheck

import (
	"fmt"
	"strings"

	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

const windowProgram = "FenOsa.exe"

func samePath(a, b string) bool { return strings.EqualFold(a, b) }

func resolved(path string) string { return winproc.ResolvedPath(path) }

func programOf(pid int) (string, error) {
	process, err := windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION, false, uint32(pid))
	if err != nil {
		return "", fmt.Errorf("OpenProcess: %w", err)
	}
	defer windows.CloseHandle(process)
	return winproc.ResolvedImage(process)
}
