// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"errors"
	"fmt"
	"io"
	"log"
	"os"
	"os/exec"
	"sync"
	"syscall"
	"unsafe"

	"FenOsaCore/internal/usertoken"

	"golang.org/x/sys/windows"
)

// launch gives the program an ordinary token when our own is elevated, and refuses to start it when there is none.
func launch(command Command) (child, error) {
	token, source, err := usertoken.Unprivileged()
	if err != nil {
		return nil, fmt.Errorf("refusing to start extra process: %w", err)
	}
	if token == 0 {
		return start(prepare(command))
	}
	defer token.Close()
	log.Printf("%s: dropping privileges via %s", label, source)
	return launchWithToken(command, token)
}

// launchWithToken: administrators may use another token only through the Secondary Logon service. Where that service is
// switched off, the direct way still works for a core that runs as SYSTEM.
func launchWithToken(command Command, token windows.Token) (child, error) {
	running, err := logonLaunch(command, token)
	if err == nil {
		return running, nil
	}
	cmd := prepare(command)
	cmd.SysProcAttr = &syscall.SysProcAttr{
		Token:         syscall.Token(token),
		HideWindow:    true,
		CreationFlags: windows.CREATE_NO_WINDOW,
	}
	running, directErr := start(cmd)
	if directErr != nil {
		return nil, errors.Join(err, fmt.Errorf("CreateProcessAsUser: %w", directErr))
	}
	return running, nil
}

var createProcessWithToken = windows.NewLazySystemDLL("advapi32.dll").NewProc("CreateProcessWithTokenW")

// logonLaunch goes through CreateProcessWithTokenW, which os/exec does not know. The service copies only the three
// standard handles into the program.
func logonLaunch(command Command, token windows.Token) (child, error) {
	path, err := exec.LookPath(command.Path)
	if err != nil {
		return nil, err
	}
	program, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return nil, err
	}
	line, err := windows.UTF16PtrFromString(windows.ComposeCommandLine(append([]string{path}, command.Args...)))
	if err != nil {
		return nil, err
	}
	environment, err := environmentBlock(withoutOurs(os.Environ()))
	if err != nil {
		return nil, err
	}
	streams, err := openStreams()
	if err != nil {
		return nil, err
	}
	// The program has its own copies soon. Ours have to go, or its output never ends.
	defer streams.closeTheirs()

	startup := windows.StartupInfo{
		Flags:      windows.STARTF_USESTDHANDLES | windows.STARTF_USESHOWWINDOW,
		ShowWindow: windows.SW_HIDE,
		StdInput:   windows.Handle(streams.input.Fd()),
		StdOutput:  windows.Handle(streams.output.write.Fd()),
		StdErr:     windows.Handle(streams.errors.write.Fd()),
	}
	startup.Cb = uint32(unsafe.Sizeof(startup))
	const withoutProfile = 0
	const flags = windows.CREATE_UNICODE_ENVIRONMENT | windows.CREATE_NO_WINDOW
	var created windows.ProcessInformation
	ok, _, err := createProcessWithToken.Call(uintptr(token), withoutProfile,
		uintptr(unsafe.Pointer(program)), uintptr(unsafe.Pointer(line)), flags,
		uintptr(unsafe.Pointer(&environment[0])), 0,
		uintptr(unsafe.Pointer(&startup)), uintptr(unsafe.Pointer(&created)))
	if ok == 0 {
		streams.closeOurs()
		return nil, fmt.Errorf("CreateProcessWithTokenW %s: %w", path, err)
	}
	windows.CloseHandle(created.Thread)

	running := &tokenChild{process: created.Process}
	for _, source := range []*os.File{streams.output.read, streams.errors.read} {
		running.output.Go(func() {
			_, _ = io.Copy(command.output(), source)
			_ = source.Close()
		})
	}
	return running, nil
}

// environmentBlock is every entry closed by a zero, and one more zero at the end.
func environmentBlock(environment []string) ([]uint16, error) {
	var block []uint16
	for _, entry := range environment {
		if entry == "" {
			continue
		}
		text, err := windows.UTF16FromString(entry)
		if err != nil {
			return nil, err
		}
		block = append(block, text...)
	}
	if len(block) == 0 {
		block = append(block, 0)
	}
	return append(block, 0), nil
}

// tokenChild is a program that os/exec did not start.
type tokenChild struct {
	output  sync.WaitGroup
	mu      sync.Mutex
	process windows.Handle // zero once the program is gone
}

func (c *tokenChild) Wait() error {
	c.mu.Lock()
	process := c.process
	c.mu.Unlock()
	if process == 0 {
		return nil
	}
	_, err := windows.WaitForSingleObject(process, windows.INFINITE)
	c.output.Wait()
	c.mu.Lock()
	defer c.mu.Unlock()
	windows.CloseHandle(c.process)
	c.process = 0
	return err
}

// Kill does nothing after Wait: by then the handle's number may stand for something else.
func (c *tokenChild) Kill() error {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.process == 0 {
		return nil
	}
	return windows.TerminateProcess(c.process, 1)
}
