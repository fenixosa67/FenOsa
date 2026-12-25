// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"bufio"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
	"time"

	"FenOsaCore/internal/parentcheck"
	"FenOsaCore/internal/winproc"

	"github.com/tailscale/go-winio"
	"golang.org/x/sys/windows"
)

// These tests run the whole hand-over between three real processes: the test itself is FenOsa, and it starts this same
// program as the stub, which starts it once more as the copy. Nothing is elevated and the task scheduler is not used;
// everything else is the real code.
const (
	roleVariable  = "ELEVATION_TEST_ROLE"
	grantVariable = "ELEVATION_TEST_GRANT"
	modeVariable  = "ELEVATION_TEST_MODE"
)

func TestMain(m *testing.M) {
	switch os.Getenv(roleVariable) {
	case "stub":
		playStub()
	case "copy":
		playCopy()
	default:
		os.Exit(m.Run())
	}
}

func playStub() {
	parentcheck.Adopt(os.Getppid())
	runStub(Mode(os.Getenv(modeVariable)), func(argument string) error {
		if os.Getenv(grantVariable) == "refuse" {
			return fmt.Errorf("run task: refused\nfor a test")
		}
		self, err := os.Executable()
		if err != nil {
			return err
		}
		// Like the scheduler: none of our environment, streams or folder, and a parent of its own.
		cmd := exec.Command(self, os.Getenv(grantVariable), argument)
		cmd.Env = []string{roleVariable + "=copy", "SystemRoot=" + os.Getenv("SystemRoot"), "XRAY_OLD=kept"}
		cmd.Dir = `C:\`
		return cmd.Start()
	})
	fmt.Println("alone")
	os.Exit(5)
}

func playCopy() {
	taken, err := takeOver(os.Args[1], os.Args[2])
	if err != nil {
		os.Exit(1)
	}
	folder, _ := os.Getwd()
	fmt.Printf("%s %d %d %t\n", taken.Mode, taken.Window, parentcheck.PID(), taken.Stub == os.Getppid())
	fmt.Println(winproc.ResolvedPath(folder))
	fmt.Println(os.Getenv("XRAY_TEST"), os.Getenv("XRAY_OLD"), os.Getenv("NOT_FOR_IT") == "", taken.Core)
	fmt.Fprintln(os.Stderr, "to stderr")
	input, _ := bufio.NewReader(os.Stdin).ReadString('\n')
	fmt.Print("read ", input)
	if taken.Channel != nil {
		_, _ = io.CopyN(taken.Channel, taken.Channel, 4)
		taken.Channel.Close()
	}
	if strings.TrimSpace(input) == "stay" {
		time.Sleep(time.Minute)
	}
	os.Exit(7)
}

func encodeGrant(t *testing.T, core, window string) string {
	t.Helper()
	text, err := json.Marshal(grant{Core: core, Window: window})
	if err != nil {
		t.Fatal(err)
	}
	return base64.RawURLEncoding.EncodeToString(text)
}

func self(t *testing.T) string {
	t.Helper()
	path, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	return path
}

func stubCommand(t *testing.T, grant string, mode Mode, socket string) (cmd *exec.Cmd, stdout, stderr *strings.Builder) {
	t.Helper()
	cmd = exec.Command(self(t))
	cmd.Dir = t.TempDir()
	cmd.Env = append(os.Environ(), roleVariable+"=stub", grantVariable+"="+grant, modeVariable+"="+string(mode),
		"FENOSA_CORE_SOCKET="+socket, "XRAY_TEST=passed", "NOT_FOR_IT=1")
	stdout, stderr = &strings.Builder{}, &strings.Builder{}
	cmd.Stdout, cmd.Stderr = stdout, stderr
	return cmd, stdout, stderr
}

func TestHandOver(t *testing.T) {
	socket := fmt.Sprintf(`\\.\pipe\fenosa-elevation-test-%d`, os.Getpid())
	listener, err := winio.ListenPipe(socket, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	echoed := make(chan string, 1)
	go func() {
		conn, err := listener.Accept()
		if err != nil {
			echoed <- err.Error()
			return
		}
		defer conn.Close()
		_, _ = conn.Write([]byte("ping"))
		answer, _ := io.ReadAll(conn)
		echoed <- string(answer)
	}()

	for _, mode := range []Mode{ModeGuard, ModeRenew, ModeCore} {
		t.Run(string(mode), func(t *testing.T) {
			cmd, stdout, stderr := stubCommand(t, encodeGrant(t, strings.ToUpper(self(t)), self(t)), mode, socket)
			cmd.Stdin = strings.NewReader("input\n")
			_ = cmd.Run()
			if code := cmd.ProcessState.ExitCode(); code != 7 {
				t.Errorf("exit code %d, stderr %s", code, stderr)
			}
			want := fmt.Sprintf("%s %d %d true\n%s\npassed kept true %s\nread input\n",
				mode, os.Getpid(), os.Getpid(), winproc.ResolvedPath(cmd.Dir), strings.ToUpper(self(t)))
			if stdout.String() != want {
				t.Errorf("stdout:\n%swant:\n%s", stdout, want)
			}
			if stderr.String() != "to stderr\n" {
				t.Errorf("stderr: %s", stderr)
			}
		})
	}
	select {
	case answer := <-echoed:
		if answer != "ping" {
			t.Errorf("the channel gave %q", answer)
		}
	case <-time.After(5 * time.Second):
		t.Error("nothing came over the channel")
	}
}

func TestRefusedHandOver(t *testing.T) {
	other := filepath.Join(os.Getenv("SystemRoot"), "System32", "cmd.exe")
	quoted := func(path string) string { return fmt.Sprintf("%q", path) }
	image := quoted(winproc.ResolvedPath(self(t)))
	tests := []struct {
		name, grant, reason string
	}{
		{"task fails", "refuse", "run task: refused for a test"},
		{"another core", encodeGrant(t, other, self(t)),
			"the stub is " + image + ", not the granted " + quoted(other)},
		{"another window", encodeGrant(t, self(t), other),
			"the stub's parent is " + image + ", not the granted " + quoted(other)},
		{"broken grant", "x",
			// The stub holds the other end too until then, so it can only wait.
			"no answer from the elevated core within 15s"},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			cmd, stdout, stderr := stubCommand(t, test.grant, ModeCore, "unused")
			_ = cmd.Run()
			if code := cmd.ProcessState.ExitCode(); code != 5 || stdout.String() != "alone\n" {
				t.Errorf("exit code %d, stdout %q", code, stdout)
			}
			got := stderr.String()
			want := "elevated core unavailable: " + test.reason + "; running without administrator rights\n"
			if !strings.EqualFold(got, want) {
				t.Errorf("stderr %swant   %s", got, want)
			}
		})
	}
}

// When the stub is ended by force, the copy must not stay behind.
func TestCopyDiesWithItsStub(t *testing.T) {
	cmd, _, _ := stubCommand(t, encodeGrant(t, self(t), self(t)), ModeGuard, "")
	read, write := io.Pipe()
	cmd.Stdout = write
	stdin, err := cmd.StdinPipe()
	if err != nil {
		t.Fatal(err)
	}
	cmd.WaitDelay = 10 * time.Second
	if err = cmd.Start(); err != nil {
		t.Fatal(err)
	}
	output := bufio.NewReader(read)
	if _, err = output.ReadString('\n'); err != nil {
		t.Fatal(err)
	}
	copies := childrenOf(t, uint32(cmd.Process.Pid))
	if len(copies) != 1 {
		t.Fatalf("%d copies", len(copies))
	}
	defer windows.CloseHandle(copies[0])
	go io.Copy(io.Discard, output)
	_, _ = io.WriteString(stdin, "stay\n")
	_ = cmd.Process.Signal(syscall.SIGKILL)
	if event, err := windows.WaitForSingleObject(copies[0], 5000); err != nil || event != windows.WAIT_OBJECT_0 {
		t.Errorf("the copy still runs: %d, %v", event, err)
		_ = windows.TerminateProcess(copies[0], 1)
	}
	_ = cmd.Wait()
}

func childrenOf(t *testing.T, parent uint32) []windows.Handle {
	t.Helper()
	processes, err := winproc.Snapshot()
	if err != nil {
		t.Fatal(err)
	}
	var children []windows.Handle
	for _, process := range processes {
		if process.Parent != parent {
			continue
		}
		handle, err := windows.OpenProcess(windows.SYNCHRONIZE|windows.PROCESS_TERMINATE, false, process.PID)
		if err != nil {
			t.Fatal(err)
		}
		children = append(children, handle)
	}
	return children
}
