// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"errors"
	"fmt"
	"log"
	"net"
	"os"
	"time"

	"FenOsaCore/internal/ipc"
	"FenOsaCore/internal/parentcheck"
	"FenOsaCore/internal/usertoken"

	"golang.org/x/sys/windows"
)

// requestLimit is how long the stub may take to say what it wants.
const requestLimit = 15 * time.Second

// RunAttach is the elevated copy. The task starts it with its own argument, the grant, and with the address of the stub.
// It ends the process in any case; run is not expected to return.
func RunAttach(arguments []string, run func(Attached)) {
	if !usertoken.Elevated() || len(arguments) != 2 {
		os.Exit(1)
	}
	taken, err := takeOver(arguments[0], arguments[1])
	if err != nil {
		os.Exit(1)
	}
	run(taken)
	os.Exit(0)
}

// heir is the elevated copy while it takes over from the stub.
type heir struct {
	address
	process windows.Handle // the stub; open until this process ends, so that its pid stays its own
	answers *os.File
	orders  lines
}

// takeOver has no way to report an error before it holds the reply pipe: the program has no console, and Windows gave
// it no standard handles. From then on the stub learns the reason and prints it.
func takeOver(grantArgument, addressArgument string) (Attached, error) {
	consent, err := parseGrant(grantArgument)
	if err != nil {
		return Attached{}, err
	}
	where, err := parseAddress(addressArgument)
	if err != nil {
		return Attached{}, err
	}
	const access = windows.PROCESS_DUP_HANDLE | windows.PROCESS_QUERY_LIMITED_INFORMATION | windows.SYNCHRONIZE
	process, err := windows.OpenProcess(access, false, where.stub)
	if err != nil {
		return Attached{}, err
	}
	h := &heir{address: where, process: process}
	if h.answers, err = h.file(where.reply, "elevation-reply"); err != nil {
		return Attached{}, err
	}
	defer h.answers.Close()
	taken, err := h.takeEverything(consent)
	if err != nil {
		_ = h.answer(failedLine(err))
	}
	return taken, err
}

// takeEverything goes in a fixed order: first the stub proves that it is the installed core, only then its request is
// read; first FenOsa proves that it is the stub's parent, only then anything of the request is used.
func (h *heir) takeEverything(consent grant) (Attached, error) {
	taken := Attached{Stub: int(h.stub), Core: consent.Core}
	if err := h.checkStub(consent.Core); err != nil {
		return taken, err
	}
	pipe, err := h.file(h.address.request, "elevation-request")
	if err != nil {
		return taken, fmt.Errorf("duplicate the request pipe: %w", err)
	}
	defer pipe.Close()
	h.orders = newLines(pipe)
	line, err := h.orders.next(requestLimit)
	if err != nil {
		return taken, fmt.Errorf("read the request: %w", err)
	}
	r, err := parseRequest(line)
	if err != nil {
		return taken, err
	}
	taken.Mode, taken.Window = r.Mode, r.Window
	if err = h.checkWindow(uint32(r.Window), consent.Window); err != nil {
		return taken, err
	}
	if err = h.become(r); err != nil {
		return taken, err
	}
	if err = h.reportReady(); err != nil {
		return taken, err
	}
	if r.Mode == ModeCore {
		taken.Channel, err = h.takeChannel(r.Window)
	}
	return taken, err
}

// become makes this process look like the stub from the outside.
func (h *heir) become(r *request) error {
	streams, err := h.takeStreams(r)
	if err != nil {
		return err
	}
	joinErr, err := h.joinJob(r.Job)
	if err != nil {
		return err
	}
	if err = install(streams); err != nil {
		return err
	}
	if joinErr != nil {
		log.Printf("elevated core: cannot join the stub's job, relying on watching it instead: %v", joinErr)
	}
	adoptEnvironment(r.Env)
	if err = os.Chdir(r.Folder); err != nil {
		return fmt.Errorf("change to the working directory: %w", err)
	}
	// The files of a renewed copy stay with the administrators: their owner could write to them.
	if r.Mode != ModeRenew {
		if err = usertoken.OwnNewObjects(); err != nil {
			log.Printf("elevated core: cannot make the user the default owner of new objects: %v", err)
		}
	}
	parentcheck.Adopt(r.Window)
	return nil
}

// joinJob ties our life to the stub's. The first error says that Windows would not let us in; we can live with that,
// because we watch the stub as well.
func (h *heir) joinJob(number uint64) (joinErr, err error) {
	job, err := h.take(number)
	if err != nil {
		return nil, fmt.Errorf("duplicate the job object: %w", err)
	}
	// The job ends its processes only when nobody holds it any more, so we must not.
	defer windows.CloseHandle(job)
	return windows.AssignProcessToJobObject(job, windows.CurrentProcess()), nil
}

// reportReady gives the stub a handle to us that is good for waiting and for the exit code, and for nothing else.
func (h *heir) reportReady() error {
	const access = windows.SYNCHRONIZE | windows.PROCESS_QUERY_LIMITED_INFORMATION
	self := windows.CurrentProcess()
	var theirs windows.Handle
	if err := windows.DuplicateHandle(self, self, h.process, &theirs, access, false, 0); err != nil {
		return fmt.Errorf("share the process handle: %w", err)
	}
	return h.answer(readyLine(os.Getpid(), uint64(theirs)))
}

// takeChannel waits without a limit: the stub connects to FenOsa in the meantime, and watches the time itself.
func (h *heir) takeChannel(window int) (net.Conn, error) {
	line, err := h.orders.next(0)
	if err != nil {
		return nil, fmt.Errorf("read the IPC pipe hand-off: %w", err)
	}
	number, err := parseChannel(line)
	if err != nil {
		return nil, err
	}
	pipe, err := h.take(number)
	if err != nil {
		return nil, fmt.Errorf("duplicate the IPC pipe: %w", err)
	}
	channel, err := openChannel(pipe, window)
	if err != nil {
		windows.CloseHandle(pipe)
		return nil, err
	}
	if err = h.answer(channelTaken); err != nil {
		channel.Close()
		return nil, err
	}
	return channel, nil
}

// openChannel asks Windows once more who is at the other end, instead of believing the stub.
func openChannel(pipe windows.Handle, window int) (net.Conn, error) {
	if kind, err := windows.GetFileType(pipe); err != nil || kind != windows.FILE_TYPE_PIPE {
		return nil, errors.New("the IPC handle is not a pipe")
	}
	if err := ipc.CheckServer(pipe, window); err != nil {
		return nil, err
	}
	channel, err := ipc.Adopt(pipe)
	if err != nil {
		return nil, fmt.Errorf("adopt the IPC pipe: %w", err)
	}
	return channel, nil
}

func (h *heir) answer(line string) error {
	_, err := h.answers.WriteString(line + "\n")
	return err
}

// take makes one of the stub's handles ours, with the same rights.
func (h *heir) take(number uint64) (windows.Handle, error) {
	var ours windows.Handle
	err := windows.DuplicateHandle(h.process, windows.Handle(number), windows.CurrentProcess(), &ours,
		0, false, windows.DUPLICATE_SAME_ACCESS)
	return ours, err
}

func (h *heir) file(number uint64, name string) (*os.File, error) {
	handle, err := h.take(number)
	if err != nil {
		return nil, err
	}
	return os.NewFile(uintptr(handle), name), nil
}
