// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"errors"
	"os"

	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
)

var settings = keeper{system: macOS{}}

// Prepare makes Address usable for sing-box. When it fails, the DNS settings must be left alone.
func Prepare() error {
	if os.Geteuid() != 0 {
		return errors.New("the core is not running as root")
	}
	return settings.prepare()
}

// AdjustInbound moves the inbound InboundTag to the port that Prepare found. FenOsa wrote port 53 into it.
func AdjustInbound(options *option.Options) { settings.adjustInbound(options) }

// Apply gives every network service Address as its DNS server, and does the same with services that appear later.
func Apply(monitor tun.DefaultInterfaceMonitor) error { return settings.apply(monitor) }

// Release puts everything back. It does nothing when there is nothing to put back.
func Release() { settings.release() }

// RestoreStale puts back what a core changed that died before its Release.
func RestoreStale() {
	if os.Geteuid() == 0 {
		settings.restoreStale()
	}
}
