// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"os"

	"golang.org/x/sys/windows"
)

type pipe struct{ read, write *os.File }

// streams are the standard handles for a program that os/exec does not start. It reads from nowhere.
type streams struct {
	input  *os.File
	output pipe
	errors pipe
}

func openStreams() (*streams, error) {
	s := &streams{}
	if err := s.open(); err != nil {
		s.closeOurs()
		s.closeTheirs()
		return nil, err
	}
	return s, nil
}

func (s *streams) open() (err error) {
	if s.output.read, s.output.write, err = os.Pipe(); err != nil {
		return err
	}
	if s.errors.read, s.errors.write, err = os.Pipe(); err != nil {
		return err
	}
	if s.input, err = os.Open(os.DevNull); err != nil {
		return err
	}
	for _, file := range s.theirs() {
		const inherit = windows.HANDLE_FLAG_INHERIT
		if err = windows.SetHandleInformation(windows.Handle(file.Fd()), inherit, inherit); err != nil {
			return err
		}
	}
	return nil
}

func (s *streams) theirs() []*os.File { return []*os.File{s.input, s.output.write, s.errors.write} }

func (s *streams) closeTheirs() { closeAll(s.theirs()) }

func (s *streams) closeOurs() { closeAll([]*os.File{s.output.read, s.errors.read}) }

// closeAll may meet files that were never opened; closing those does nothing.
func closeAll(files []*os.File) {
	for _, file := range files {
		_ = file.Close()
	}
}
