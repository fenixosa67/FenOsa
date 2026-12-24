// FenOsa · 2026-12-23 · GPL-3.0

//go:build !windows && !linux && !darwin

package proclist

import "errors"

// List has no source on this system.
func List() ([]Entry, error) { return nil, errors.New("not supported") }
