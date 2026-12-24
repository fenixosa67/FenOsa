// FenOsa · 2026-12-23 · GPL-3.0

package winproc

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestDrivePath(t *testing.T) {
	volumes := Volumes{
		{`\Device\Mup`, `\`},
		{`\Device\HarddiskVolume1`, "D:"},
		{`\Device\HarddiskVolume10`, "E:"},
	}
	tests := map[string]string{
		`\Device\HarddiskVolume1\a\b.exe`: `D:\a\b.exe`,
		`\Device\HarddiskVolume10\a.exe`:  `E:\a.exe`, // not D:0\a.exe
		`\device\harddiskvolume1\a.exe`:   `D:\a.exe`,
		`\Device\Mup\server\share\a.exe`:  `\\server\share\a.exe`,
		`\Device\HarddiskVolume1`:         "",
		`\Device\HarddiskVolume11\a.exe`:  "",
		`C:\Windows\explorer.exe`:         "",
		"":                                "",
	}
	for device, want := range tests {
		if got := volumes.DrivePath(device); got != want {
			t.Errorf("DrivePath(%q) = %q, want %q", device, got, want)
		}
	}
}

func TestWithoutLongPrefix(t *testing.T) {
	tests := map[string]string{
		`\\?\C:\a`:           `C:\a`,
		`\\?\UNC\server\s\a`: `\\server\s\a`,
		`C:\a`:               `C:\a`,
	}
	for path, want := range tests {
		if got := withoutLongPrefix(path); got != want {
			t.Errorf("withoutLongPrefix(%q) = %q, want %q", path, got, want)
		}
	}
}

func TestSnapshotKnowsThisProcess(t *testing.T) {
	processes, err := Snapshot()
	if err != nil {
		t.Fatal(err)
	}
	self, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	for _, process := range processes {
		if int(process.PID) != os.Getpid() {
			continue
		}
		if int(process.Parent) != os.Getppid() || !strings.EqualFold(process.Name, filepath.Base(self)) {
			t.Errorf("got %+v, want parent %d and name %s", process, os.Getppid(), filepath.Base(self))
		}
		return
	}
	t.Error("this process is not in the snapshot")
}

func TestResolvedPathFollowsJunctions(t *testing.T) {
	folder := ResolvedPath(t.TempDir())
	real, link := filepath.Join(folder, "real"), filepath.Join(folder, "link")
	if err := os.Mkdir(real, 0o755); err != nil {
		t.Fatal(err)
	}
	file := filepath.Join(real, "a.txt")
	if err := os.WriteFile(file, nil, 0o644); err != nil {
		t.Fatal(err)
	}
	if output, err := exec.Command("cmd", "/c", "mklink", "/J", link, real).CombinedOutput(); err != nil {
		t.Skipf("no junction: %v: %s", err, output)
	}
	if got := ResolvedPath(filepath.Join(link, "a.txt")); got != file {
		t.Errorf("got %q, want %q", got, file)
	}
	if missing := filepath.Join(folder, "missing"); ResolvedPath(missing) != missing {
		t.Error("a missing path must come back unchanged")
	}
}
