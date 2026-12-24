// FenOsa · 2026-12-23 · GPL-3.0

package proclist

import (
	"os"
	"strconv"
	"strings"
)

// List leaves out the processes whose program this user may not see, and the kernel's own threads.
func List() ([]Entry, error) {
	folders, err := os.ReadDir("/proc")
	if err != nil {
		return nil, err
	}
	var entries []Entry
	for _, folder := range folders {
		pid, err := strconv.ParseUint(folder.Name(), 10, 32)
		if err != nil || !folder.IsDir() {
			continue
		}
		path, err := os.Readlink("/proc/" + folder.Name() + "/exe")
		if err != nil || path == "" {
			continue
		}
		// A program that was updated while it runs carries this mark; the rule is meant for its next start too.
		entries = append(entries, program(uint32(pid), strings.TrimSuffix(path, " (deleted)")))
	}
	return entries, nil
}
