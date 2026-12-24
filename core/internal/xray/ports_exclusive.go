// FenOsa · 2026-12-23 · GPL-3.0

//go:build !linux && !darwin

package xray

import "net"

// A port has one owner here. A reserved port is given up right before the instance takes it; if somebody else is
// faster, the start fails and is tried again.
const listenersSharePorts = false

var reservation net.ListenConfig
