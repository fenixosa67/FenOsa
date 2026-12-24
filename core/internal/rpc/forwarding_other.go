// FenOsa · 2026-12-23 · GPL-3.0

//go:build !windows

package rpc

import "github.com/sagernet/sing-box/adapter"

// watchForwarding has nothing to watch: only Windows ignores the interface that a socket asks for.
func watchForwarding(adapter.NetworkManager) (stop func()) { return nil }
