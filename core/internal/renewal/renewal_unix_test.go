// FenOsa · 2026-12-25 · GPL-3.0

//go:build unix

package renewal

import (
	"crypto/sha256"
	"os"
	"path/filepath"
	"testing"
)

func TestAdopt(t *testing.T) {
	r := &release{version: "1.2.0", sums: map[string][sha256.Size]byte{"FenoCore": sha256.Sum256([]byte("new"))}}
	write := func(t *testing.T, content string) string {
		core := filepath.Join(t.TempDir(), "FenoCore")
		if err := os.WriteFile(core, []byte(content), 0o755); err != nil {
			t.Fatal(err)
		}
		return core
	}
	state := func(t *testing.T, core string) (os.FileMode, string) {
		about, err := os.Stat(core)
		if err != nil {
			t.Fatal(err)
		}
		content, _ := os.ReadFile(core)
		if left, _ := filepath.Glob(core + "?*"); len(left) != 0 {
			t.Errorf("left behind: %v", left)
		}
		return about.Mode(), string(content)
	}
	// Without administrator rights the file can only go to ourselves.
	give := func(core string) error { return adopt(core, r, os.Getuid(), os.Getgid()) }

	t.Run("the core of the release", func(t *testing.T) {
		core := write(t, "new")
		open, err := os.OpenFile(core, os.O_WRONLY, 0)
		if err != nil {
			t.Fatal(err)
		}
		defer open.Close()
		if err = give(core); err != nil {
			t.Fatal(err)
		}
		_, _ = open.WriteString("bad")
		if mode, content := state(t, core); mode != 0o755|os.ModeSetuid || content != "new" {
			t.Errorf("%v %q", mode, content)
		}
	})
	t.Run("another file", func(t *testing.T) {
		core := write(t, "bad")
		if give(core) == nil {
			t.Error("accepted")
		}
		if mode, content := state(t, core); mode != 0o755 || content != "bad" {
			t.Errorf("%v %q", mode, content)
		}
	})
	t.Run("a link", func(t *testing.T) {
		original := write(t, "new")
		core := filepath.Join(t.TempDir(), "FenoCore")
		if err := os.Symlink(original, core); err != nil {
			t.Fatal(err)
		}
		if give(core) == nil {
			t.Error("accepted")
		}
		if mode, _ := state(t, original); mode != 0o755 {
			t.Error(mode)
		}
	})
	t.Run("a file that the release does not have", func(t *testing.T) {
		core := write(t, "new")
		other := filepath.Join(filepath.Dir(core), "Other")
		if err := os.Rename(core, other); err != nil {
			t.Fatal(err)
		}
		if give(other) == nil {
			t.Error("accepted")
		}
	})
	if os.Geteuid() != 0 {
		t.Run("without rights", func(t *testing.T) {
			if Adopt([]string{write(t, "new"), "list"}) == nil {
				t.Error("accepted")
			}
		})
	}
}
