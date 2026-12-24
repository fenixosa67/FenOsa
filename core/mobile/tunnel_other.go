// FenOsa · 2026-12-24 · GPL-3.0

//go:build !linux

package mobile

import "errors"

// The package is for Android. Elsewhere only its tests run, and they need no tunnel.
func tunnelName(int) (string, error) { return "", errors.ErrUnsupported }

func closeFile(int) {}
