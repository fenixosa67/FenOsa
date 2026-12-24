// FenOsa · 2026-12-23 · GPL-3.0

//go:build !darwin

package sysdns

import (
	"errors"

	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
)

// Elsewhere the Tun alone catches the system's queries.

func Prepare() error { return errors.ErrUnsupported }

func AdjustInbound(*option.Options) {}

func Apply(tun.DefaultInterfaceMonitor) error { return errors.ErrUnsupported }

func Release() {}

func RestoreStale() {}
