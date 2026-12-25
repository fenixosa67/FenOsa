// FenOsa · 2026-12-25 · GPL-3.0

package renewal

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/json"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"
)

// consoleProgram is this test itself, which is one.
func consoleProgram(t *testing.T) []byte {
	t.Helper()
	path, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	content, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return content
}

func TestMain(m *testing.M) {
	if os.Getenv("RENEWAL_TEST_WAIT") != "" {
		_, _ = io.Copy(io.Discard, os.Stdin)
		os.Exit(0)
	}
	os.Exit(m.Run())
}

func put(t *testing.T, folder, name string, content []byte) string {
	t.Helper()
	path := filepath.Join(folder, name)
	if err := os.WriteFile(path, content, 0o755); err != nil {
		t.Fatal(err)
	}
	return path
}

func recordIn(t *testing.T, folder string) map[string]any {
	t.Helper()
	text, err := os.ReadFile(filepath.Join(folder, recordName))
	if err != nil {
		t.Fatal(err)
	}
	record := make(map[string]any)
	if err = json.Unmarshal(text, &record); err != nil {
		t.Fatal(err)
	}
	return record
}

const oldRecord = `{"core":"C:\\Feno\\FenoCore.exe","gui":"C:\\Feno\\Feno.exe","sid":"S-1-5","version":"1.1.1","size":1,"mtime":2,"cronet_size":3,"cronet_mtime":4}`

func TestReplaceARunningCopy(t *testing.T) {
	from, to := t.TempDir(), t.TempDir()
	program := consoleProgram(t)
	fresh := append(bytes.Clone(program), "new"...)
	source := put(t, from, coreName, fresh)
	written := time.Date(2026, 12, 25, 10, 0, 0, 123_000_000, time.UTC)
	if err := os.Chtimes(source, written, written); err != nil {
		t.Fatal(err)
	}
	put(t, from, libraryName, []byte("new library"))
	put(t, to, recordName, []byte(oldRecord))
	put(t, to, libraryName, []byte("old library"))
	put(t, to, "FenoCore.1.old", []byte("left over"))
	running := exec.Command(put(t, to, coreName, program))
	running.Env = append(os.Environ(), "RENEWAL_TEST_WAIT=1")
	stdin, err := running.StdinPipe()
	if err != nil {
		t.Fatal(err)
	}
	if err = running.Start(); err != nil {
		t.Fatal(err)
	}
	defer running.Wait()
	defer stdin.Close()

	r := &release{version: "1.2.0", sums: map[string][sha256.Size]byte{
		coreName: sha256.Sum256(fresh), libraryName: sha256.Sum256([]byte("new library")),
	}}
	if err = replaceAll(from, to, r); err != nil {
		t.Fatal(err)
	}
	content, _ := os.ReadFile(filepath.Join(to, coreName))
	at := binary.LittleEndian.Uint32(content[0x3C:]) + 24 + 68
	if binary.LittleEndian.Uint16(content[at:]) != 2 {
		t.Error("the copy still is a console program")
	}
	content[at] = 3
	if !bytes.Equal(content, fresh) {
		t.Error("the copy differs from the release")
	}
	if library, _ := os.ReadFile(filepath.Join(to, libraryName)); string(library) != "new library" {
		t.Errorf("library: %q", library)
	}
	record := recordIn(t, to)
	want := map[string]any{
		"core": `C:\Feno\FenoCore.exe`, "gui": `C:\Feno\Feno.exe`, "sid": "S-1-5", "version": "1.2.0",
		"size": float64(len(fresh)), "mtime": float64(written.UnixMilli()), "cronet_size": float64(11),
	}
	for name, value := range want {
		if record[name] != value {
			t.Errorf("%s: %v, want %v", name, record[name], value)
		}
	}
}

func TestReplaceTakesNothingButTheRelease(t *testing.T) {
	from, to := t.TempDir(), t.TempDir()
	program := consoleProgram(t)
	put(t, from, coreName, program)
	put(t, from, libraryName, []byte("somebody else's"))
	put(t, to, recordName, []byte(oldRecord))
	put(t, to, coreName, []byte("old core"))
	r := &release{version: "1.2.0", sums: map[string][sha256.Size]byte{
		coreName: sha256.Sum256(program), libraryName: sha256.Sum256([]byte("new library")),
	}}
	if replaceAll(from, to, r) == nil {
		t.Error("accepted")
	}
	if core, _ := os.ReadFile(filepath.Join(to, coreName)); string(core) != "old core" {
		t.Error("the core was replaced all the same")
	}
	if recordIn(t, to)["version"] != "1.1.1" {
		t.Error("the record was changed all the same")
	}
}
