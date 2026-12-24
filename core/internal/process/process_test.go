// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"bytes"
	"io"
	"log"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"
)

const role = "PROCESS_TEST_ROLE"

// The test program is also the extra core that the tests start.
func TestMain(m *testing.M) {
	switch os.Getenv(role) {
	case "talk":
		os.Stdout.WriteString("out:" + os.Getenv("FENOSA_CORE_SOCKET") + ":" + strings.Join(os.Args[1:], ","))
		os.Stderr.WriteString("err")
		os.Exit(0)
	case "stay":
		time.Sleep(time.Minute)
		os.Exit(0)
	}
	os.Exit(m.Run())
}

// capture collects the log and what the package prints for the window.
func capture(t *testing.T, run func()) (logged, printed string) {
	t.Helper()
	var text bytes.Buffer
	log.SetOutput(&text)
	defer log.SetOutput(os.Stderr)
	read, write, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	stdout := os.Stdout
	os.Stdout = write
	run()
	os.Stdout = stdout
	write.Close()
	output, _ := io.ReadAll(read)
	return text.String(), string(output)
}

func gone(t *testing.T, path string) bool {
	t.Helper()
	for range 100 {
		if _, err := os.Stat(path); os.IsNotExist(err) {
			return true
		}
		time.Sleep(50 * time.Millisecond)
	}
	return false
}

func TestOutputAndScratchOfAProgramThatEnds(t *testing.T) {
	t.Setenv(role, "talk")
	t.Setenv("FENOSA_CORE_SOCKET", "secret")
	path, scratch, err := WriteConfig("content")
	if err != nil {
		t.Fatal(err)
	}
	if content, _ := os.ReadFile(path); string(content) != "content" {
		t.Errorf("the file holds %q", content)
	}
	self, _ := os.Executable()
	logged, printed := capture(t, func() {
		if _, err := Start(Command{Path: self, Args: []string{"-c", path}, Scratch: scratch}); err != nil {
			t.Error(err)
		}
		if !gone(t, path) {
			t.Error("the config file is still there")
		}
	})
	if !strings.Contains(logged, "Extra Core:out::-c,"+path) || !strings.Contains(logged, "Extra Core:err") {
		t.Errorf("log: %s", logged)
	}
	if want := self + " : process started, waiting for it to end\nExtra process exited unexpectedly\n"; printed != want {
		t.Errorf("printed %q, want %q", printed, want)
	}
}

func TestStopIsNoSurprise(t *testing.T) {
	t.Setenv(role, "stay")
	self, _ := os.Executable()
	scratch := filepath.Join(t.TempDir(), "folder")
	if err := os.MkdirAll(filepath.Join(scratch, "sub"), 0o755); err != nil {
		t.Fatal(err)
	}
	logged, printed := capture(t, func() {
		running, err := Start(Command{Path: self, Quiet: true, Scratch: scratch})
		if err != nil {
			t.Error(err)
			return
		}
		running.Stop()
		running.Stop()
		time.Sleep(300 * time.Millisecond)
	})
	if strings.Contains(printed, "unexpectedly") || logged != "" {
		t.Errorf("printed %q, logged %q", printed, logged)
	}
	if !gone(t, scratch) {
		t.Error("the scratch folder is still there")
	}
}

func TestFailedStartCleansUp(t *testing.T) {
	_, scratch, err := WriteConfig("content")
	if err != nil {
		t.Fatal(err)
	}
	if _, err = Start(Command{Path: filepath.Join(t.TempDir(), "missing"), Scratch: scratch}); err == nil {
		t.Error("a missing program was started")
	}
	if !gone(t, scratch) {
		t.Error("the config file is still there")
	}
}

func TestWithoutOurs(t *testing.T) {
	got := withoutOurs([]string{"A=1", "FENOSA_GUARD=1", "Fenosa_X=2", "NOT_FENOSA_=3", "=C:=C:\\", "odd", "FENOSA_"})
	if want := []string{"A=1", "NOT_FENOSA_=3", "=C:=C:\\", "odd", "FENOSA_"}; !slices.Equal(got, want) {
		t.Errorf("got %q, want %q", got, want)
	}
}

func TestAccountOf(t *testing.T) {
	guard := uint32(77)
	tests := []struct {
		name     string
		memberOf []string
		guard    *uint32
		gid      uint32
		groups   []uint32
	}{
		{"ordinary", []string{"100", "27"}, nil, 100, []uint32{100, 27}},
		{"unknown user", nil, nil, 100, []uint32{100}},
		{"odd group names", []string{"x", "-1"}, nil, 100, []uint32{100}},
		{"kill switch", []string{"100", "27"}, &guard, 77, []uint32{100, 27}},
		{"kill switch, own group not listed", []string{"27"}, &guard, 77, []uint32{27, 100}},
		{"kill switch, unknown user", nil, &guard, 77, []uint32{100}},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			got := accountOf(1000, 100, test.memberOf, test.guard)
			if got.uid != 1000 || got.gid != test.gid || !slices.Equal(got.groups, test.groups) {
				t.Errorf("got %+v", got)
			}
		})
	}
}

func TestForUser(t *testing.T) {
	got := forUser([]string{"HOME=/root", "PATH=/bin", "USER=root", "LOGNAME=root", "HOMEX=1"}, "/home/a", "a")
	if want := []string{"PATH=/bin", "HOMEX=1", "HOME=/home/a", "USER=a", "LOGNAME=a"}; !slices.Equal(got, want) {
		t.Errorf("got %q, want %q", got, want)
	}
}
