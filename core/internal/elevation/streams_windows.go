// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"fmt"
	"log"
	"os"
	"runtime/debug"
	"strings"
	"syscall"

	"golang.org/x/sys/windows"
)

// stream is one of the three standard handles, with all the places where Windows and Go keep it.
type stream struct {
	name   string
	which  uint32
	access uint32
	system *syscall.Handle
	file   **os.File
	handle windows.Handle
}

func (h *heir) takeStreams(r *request) ([]stream, error) {
	streams := []stream{
		{"/dev/stdin", windows.STD_INPUT_HANDLE, windows.GENERIC_READ, &syscall.Stdin, &os.Stdin, 0},
		{"/dev/stdout", windows.STD_OUTPUT_HANDLE, windows.GENERIC_WRITE, &syscall.Stdout, &os.Stdout, 0},
		{"/dev/stderr", windows.STD_ERROR_HANDLE, windows.GENERIC_WRITE, &syscall.Stderr, &os.Stderr, 0},
	}
	for i, number := range []uint64{r.Stdin, r.Stdout, r.Stderr} {
		var err error
		if number == 0 {
			streams[i].handle, err = openNull(streams[i].access)
		} else {
			streams[i].handle, err = h.take(number)
		}
		if err != nil {
			return nil, fmt.Errorf("take over %s: %w", streams[i].name, err)
		}
	}
	return streams, nil
}

func openNull(access uint32) (windows.Handle, error) {
	name, err := windows.UTF16PtrFromString(os.DevNull)
	if err != nil {
		return 0, err
	}
	const share = windows.FILE_SHARE_READ | windows.FILE_SHARE_WRITE
	return windows.CreateFile(name, access, share, nil, windows.OPEN_EXISTING, 0, 0)
}

// install puts the streams in place. Windows has to know them too: that is where the runtime writes when it crashes.
func install(streams []stream) error {
	for _, s := range streams {
		if err := windows.SetStdHandle(s.which, s.handle); err != nil {
			return fmt.Errorf("set %s: %w", s.name, err)
		}
		// This comes before NewFile, which looks closer at a handle unless it is syscall.Stdin, and hangs on a pipe
		// that somebody is reading from (go.dev/issue/75949).
		*s.system = syscall.Handle(s.handle)
		*s.file = os.NewFile(uintptr(s.handle), s.name)
	}
	log.SetOutput(os.Stderr)
	return nil
}

// adoptEnvironment filters again: the list came from the stub, which has fewer rights than we do.
func adoptEnvironment(environment map[string]string) {
	for name, value := range environment {
		if !passes(name) {
			continue
		}
		if err := os.Setenv(name, value); err != nil {
			log.Printf("elevated core: cannot set %s: %v", name, err)
			continue
		}
		if strings.EqualFold(name, "GOTRACEBACK") {
			// The runtime has read the variable long ago.
			debug.SetTraceback(value)
		}
	}
}
