// FenOsa · 2026-12-23 · GPL-3.0

package parentcheck

import (
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

const role = "FENOSA_PARENTCHECK_TEST"

// The test program plays all three parts: with a role set it is the window (starts the core) or the core (checks).
func TestMain(m *testing.M) {
	switch os.Getenv(role) {
	case "window":
		core := exec.Command(os.Getenv("FENOSA_PARENTCHECK_CORE"))
		core.Env = append(os.Environ(), role+"=core")
		core.Stdout = os.Stdout
		if core.Run() != nil {
			os.Exit(1)
		}
		os.Exit(0)
	case "core":
		if err := check(PID()); err != nil {
			os.Stdout.WriteString(err.Error())
			os.Exit(1)
		}
		os.Exit(0)
	}
	os.Exit(m.Run())
}

func install(t *testing.T, path string) string {
	t.Helper()
	if runtime.GOOS == "windows" {
		path += ".exe"
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	self, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	source, err := os.Open(self)
	if err != nil {
		t.Fatal(err)
	}
	defer source.Close()
	target, err := os.OpenFile(path, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o755)
	if err != nil {
		t.Fatal(err)
	}
	defer target.Close()
	if _, err = io.Copy(target, source); err != nil {
		t.Fatal(err)
	}
	return path
}

func TestOnlyTheWindowNextDoorMayStartTheCore(t *testing.T) {
	folder := t.TempDir()
	core := install(t, filepath.Join(folder, "app", "FenOsaCore"))
	tests := []struct {
		name   string
		window string
		want   bool
	}{
		{"the window of this install", install(t, filepath.Join(folder, "app", "FenOsa")), true},
		{"another program in the folder", install(t, filepath.Join(folder, "app", "Other")), false},
		{"a longer name", install(t, filepath.Join(folder, "app", "FenOsa2")), false},
		{"a FenOsa somewhere else", install(t, filepath.Join(folder, "elsewhere", "FenOsa")), false},
		{"a FenOsa below the folder", install(t, filepath.Join(folder, "app", "sub", "FenOsa")), false},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			window := exec.Command(test.window)
			window.Env = append(os.Environ(), role+"=window", "FENOSA_PARENTCHECK_CORE="+core)
			output, err := window.Output()
			if (err == nil) != test.want {
				t.Errorf("accepted: %v, want %v (%s)", err == nil, test.want, output)
			}
			if !test.want && !strings.HasPrefix(string(output), "parent check failed: unexpected parent ") {
				t.Errorf("unexpected text: %s", output)
			}
		})
	}
}
