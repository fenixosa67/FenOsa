// FenOsa · 2026-12-23 · GPL-3.0

package proclist

import (
	"os"
	"path/filepath"
	"runtime"
	"testing"
)

func TestListFindsThisProgram(t *testing.T) {
	entries, err := List()
	if err != nil {
		t.Fatal(err)
	}
	self, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	found := false
	for _, entry := range entries {
		if entry.Name == "" || (entry.Path != "" && entry.Name != filepath.Base(entry.Path)) {
			t.Errorf("name and path disagree: %+v", entry)
		}
		if entry.Service != "" && runtime.GOOS != "windows" {
			t.Errorf("a service outside Windows: %+v", entry)
		}
		if entry.Service == "" && int(entry.PID) == os.Getpid() {
			found = true
			if filepath.Base(entry.Path) != filepath.Base(self) {
				t.Errorf("got %s, want %s", entry.Path, self)
			}
		}
	}
	if !found {
		t.Error("the test's own process is missing")
	}
}
