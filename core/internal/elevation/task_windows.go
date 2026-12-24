// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"errors"
	"fmt"
	"runtime"

	"github.com/go-ole/go-ole"
	"github.com/go-ole/go-ole/oleutil"
)

// Flags of IRegisteredTask::RunEx.
const (
	ignoreConstraints = 0x2 // such as "not on battery"
	useSessionID      = 0x4
)

const alreadyInitialized = 1 // S_FALSE, which go-ole takes for an error

// runTask starts the task in the given session. Windows asks no consent for a task of the caller's own user.
func runTask(path, argument string, session uint32) error {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	if err := ole.CoInitializeEx(0, ole.COINIT_MULTITHREADED); err != nil {
		if code, known := errors.AsType[*ole.OleError](err); !known || code.Code() != alreadyInitialized {
			return fmt.Errorf("initialize COM: %w", err)
		}
	}
	defer ole.CoUninitialize()

	scheduler, err := taskScheduler()
	if err != nil {
		return fmt.Errorf("task scheduler: %w", err)
	}
	defer scheduler.Release()
	if _, err = oleutil.CallMethod(scheduler, "Connect"); err != nil {
		return fmt.Errorf("connect to the task scheduler: %w", err)
	}
	root, err := oleutil.CallMethod(scheduler, "GetFolder", `\`)
	if err != nil {
		return fmt.Errorf("task scheduler root folder: %w", err)
	}
	defer root.Clear()
	task, err := oleutil.CallMethod(root.ToIDispatch(), "GetTask", path)
	if err != nil {
		return fmt.Errorf("task %s: %w", path, err)
	}
	defer task.Clear()
	started, err := oleutil.CallMethod(task.ToIDispatch(), "RunEx",
		argument, int32(ignoreConstraints|useSessionID), int32(session), "")
	if err != nil {
		return fmt.Errorf("run task %s: %w", path, err)
	}
	_ = started.Clear()
	return nil
}

func taskScheduler() (*ole.IDispatch, error) {
	object, err := oleutil.CreateObject("Schedule.Service")
	if err != nil {
		return nil, err
	}
	defer object.Release()
	return object.QueryInterface(ole.IID_IDispatch)
}
