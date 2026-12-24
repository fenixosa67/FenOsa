// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"errors"
	"fmt"
	"log"
	"os"
	"strings"
	"time"
	"unsafe"

	"FenOsaCore/internal/ipc"
	"FenOsaCore/internal/parentcheck"
	"FenOsaCore/internal/usertoken"
	"FenOsaCore/internal/winproc"

	"golang.org/x/sys/windows"
)

const (
	// answerLimit is how long the task may need to start the elevated copy, and the copy to answer.
	answerLimit = 15 * time.Second
	// farewellLimit is how long the copy may go on after FenOsa is gone.
	farewellLimit = 10 * time.Second
	// stillActive stands in place of the exit code while a process runs.
	stillActive = 259
)

// Requested tells whether FenOsa wants an elevated core and this one is not.
func Requested() bool { return os.Getenv(TaskVariable) != "" && !usertoken.Elevated() }

// stub is the side without rights.
type stub struct {
	window  windows.Handle
	job     windows.Handle // held here only; when the stub dies, Windows ends the elevated copy with it
	copy    windows.Handle
	orders  *os.File // to the copy
	replies *os.File // from it
	lines   lines    // of replies
}

// RunStub ends this process with the exit code of the elevated copy. It returns only when there is no such copy; the
// caller then goes on without administrator rights. Until then nothing has been printed on stdout.
func RunStub(mode Mode) {
	task := os.Getenv(TaskVariable)
	// Without the copy this process starts programs of its own, and they must not find the variable.
	_ = os.Unsetenv(TaskVariable)
	runStub(mode, func(argument string) error {
		session, err := winproc.Session(windows.GetCurrentProcessId())
		if err != nil {
			return fmt.Errorf("read the session id: %w", err)
		}
		return runTask(task, argument, session)
	})
}

// runStub leaves it to launch how the copy is started.
func runStub(mode Mode, launch func(argument string) error) {
	s := &stub{}
	err := s.begin(mode, launch)
	if err != nil {
		s.abandon()
		fmt.Fprintf(os.Stderr, "elevated core unavailable: %s; running without administrator rights\n", oneLine(err.Error()))
		return
	}
	if mode == ModeCore {
		if err = s.handOverChannel(os.Getenv("FENOSA_CORE_SOCKET")); err != nil {
			log.Fatal(err)
		}
	}
	s.orders.Close()
	s.replies.Close()
	code, err := s.outlive()
	if err != nil {
		log.Fatal(err)
	}
	os.Exit(code)
}

// begin has launch start the copy, tells it everything, and waits until it is ready.
func (s *stub) begin(mode Mode, launch func(argument string) error) error {
	var err error
	// An open handle keeps the pid from going to another process as long as we watch it.
	s.window, err = windows.OpenProcess(windows.SYNCHRONIZE, false, uint32(parentcheck.PID()))
	if err != nil {
		return fmt.Errorf("open FenOsa's process: %w", err)
	}
	if s.job, err = lethalJob(); err != nil {
		return fmt.Errorf("create a job object: %w", err)
	}
	var theirOrders, ourOrders, ourReplies, theirReplies windows.Handle
	if err = windows.CreatePipe(&theirOrders, &ourOrders, nil, 0); err != nil {
		return fmt.Errorf("create a pipe: %w", err)
	}
	// Once the copy has its duplicates, ours have to go, or neither side would notice the end of the other.
	defer windows.CloseHandle(theirOrders)
	s.orders = os.NewFile(uintptr(ourOrders), "elevation-request")
	if err = windows.CreatePipe(&ourReplies, &theirReplies, nil, 0); err != nil {
		return fmt.Errorf("create a pipe: %w", err)
	}
	defer windows.CloseHandle(theirReplies)
	s.replies = os.NewFile(uintptr(ourReplies), "elevation-reply")
	s.lines = newLines(s.replies)

	request, err := describe(mode, s.job)
	if err != nil {
		return err
	}
	where := address{stub: uint32(os.Getpid()), request: uint64(theirOrders), reply: uint64(theirReplies)}
	if err = launch(where.String()); err != nil {
		return err
	}
	// In the background: a copy that never comes up never empties the pipe, and the limit below has to work all the same.
	go func() { _, _ = s.orders.WriteString(request + "\n") }()
	answer, err := s.next()
	if err != nil {
		return err
	}
	s.copy, err = processFrom(answer)
	return err
}

// abandon also ends a copy that comes up too late: it joins the job before it answers.
func (s *stub) abandon() {
	for _, handle := range []windows.Handle{s.job, s.window} {
		if handle != 0 {
			windows.CloseHandle(handle)
		}
	}
	_ = s.orders.Close()
	_ = s.replies.Close()
}

// lethalJob is a job object that ends its processes when its last handle is closed.
func lethalJob() (windows.Handle, error) {
	job, err := windows.CreateJobObject(nil, nil)
	if err != nil {
		return 0, err
	}
	var limits windows.JOBOBJECT_EXTENDED_LIMIT_INFORMATION
	limits.BasicLimitInformation.LimitFlags = windows.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
	_, err = windows.SetInformationJobObject(job, windows.JobObjectExtendedLimitInformation,
		uintptr(unsafe.Pointer(&limits)), uint32(unsafe.Sizeof(limits)))
	if err != nil {
		windows.CloseHandle(job)
		return 0, err
	}
	return job, nil
}

func describe(mode Mode, job windows.Handle) (string, error) {
	folder, err := os.Getwd()
	if err != nil {
		return "", fmt.Errorf("read the working directory: %w", err)
	}
	r := request{
		Version: protocolVersion,
		Mode:    mode,
		Window:  parentcheck.PID(),
		Stdin:   standardHandle(windows.STD_INPUT_HANDLE),
		Stdout:  standardHandle(windows.STD_OUTPUT_HANDLE),
		Stderr:  standardHandle(windows.STD_ERROR_HANDLE),
		Job:     uint64(job),
		Folder:  folder,
		Env:     passing(os.Environ()),
	}
	return r.line()
}

func standardHandle(which uint32) uint64 {
	handle, err := windows.GetStdHandle(which)
	if err != nil || handle == windows.InvalidHandle {
		return 0
	}
	return uint64(handle)
}

// processFrom takes the copy's process handle out of its answer, and makes sure that it is one.
func processFrom(answer string) (windows.Handle, error) {
	pid, process, err := parseReady(answer)
	if err != nil {
		return 0, err
	}
	actual, err := windows.GetProcessId(windows.Handle(process))
	if err != nil || actual != pid {
		return 0, fmt.Errorf("the elevated core's process handle does not refer to pid %d", pid)
	}
	return windows.Handle(process), nil
}

// next is the copy's next answer. Its own report of a failure becomes the error.
func (s *stub) next() (string, error) {
	line, err := s.lines.next(answerLimit)
	if _, late := errors.AsType[lateError](err); late {
		return "", fmt.Errorf("no answer from the elevated core within %v", answerLimit)
	}
	if err != nil {
		return "", errors.New("the elevated core closed its reply pipe")
	}
	if message, failed := strings.CutPrefix(line, failedPrefix); failed {
		return "", errors.New(message)
	}
	return line, nil
}

// handOverChannel connects to FenOsa only now that the copy is ready: FenOsa asks the core for its rights right after
// the connection, and wants the copy's answer.
func (s *stub) handOverChannel(socket string) error {
	if socket == "" {
		return errors.New("FENOSA_CORE_SOCKET not set")
	}
	channel, err := ipc.ConnectHandle(socket, parentcheck.PID())
	if err != nil {
		return err
	}
	// While we hold it, FenOsa would not see that the copy hung up.
	defer windows.CloseHandle(channel)
	_, err = s.orders.WriteString(channelLine(uint64(channel)) + "\n")
	var answer string
	if err == nil {
		answer, err = s.next()
	}
	if err == nil && answer != channelTaken {
		err = fmt.Errorf("unexpected answer %q", answer)
	}
	if err != nil {
		return fmt.Errorf("hand the IPC pipe to the elevated core: %w", err)
	}
	return nil
}

// outlive waits for the copy's end and returns its exit code. When FenOsa ends first, the copy notices it too and gets
// time to clean up; our own end then takes it away for good.
func (s *stub) outlive() (int, error) {
	const windowGone = windows.WAIT_OBJECT_0 + 1
	first, err := windows.WaitForMultipleObjects([]windows.Handle{s.copy, s.window}, false, windows.INFINITE)
	if err != nil {
		return 0, fmt.Errorf("wait for the elevated core: %w", err)
	}
	if first == windowGone {
		_, _ = windows.WaitForSingleObject(s.copy, uint32(farewellLimit.Milliseconds()))
	}
	var code uint32
	if err = windows.GetExitCodeProcess(s.copy, &code); err != nil {
		return 0, fmt.Errorf("read the elevated core's exit code: %w", err)
	}
	if code == stillActive {
		return 0, errors.New("parent exited")
	}
	return int(code), nil
}
