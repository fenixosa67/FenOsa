// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"log"
	"time"

	"FenOsaCore/internal/pfctl"

	E "github.com/sagernet/sing/common/exceptions"
)

// redirect lets sing-box listen on another port than 53. Internet Sharing's DNS proxy wants port 53 of all addresses,
// and macOS refuses it that while somebody else listens on port 53 of a single one.
func (k *keeper) redirect() (uint16, error) {
	target, err := k.system.reserve()
	if err != nil {
		return 0, err
	}
	defer target.close()
	if err = k.holdFilter(); err != nil {
		return 0, E.Cause(err, "enable pf")
	}
	k.own.Redirect = true
	if err = k.save(); err != nil {
		return 0, err
	}
	if err = k.system.loadRedirect(target.port()); err != nil {
		return 0, err
	}
	return target.port(), target.check()
}

// holdFilter keeps a reference that comes together with an error too, so that it gets released.
func (k *keeper) holdFilter() error {
	ref, err := k.system.enableFilter()
	if ref.Held() {
		k.own.setReference(ref)
	}
	return err
}

func (k *keeper) dropRedirect() error {
	k.redirectBroken = false
	var err error
	if k.own.Redirect {
		err = k.system.flushRedirect()
		k.own.Redirect = err != nil
	}
	if ref := k.own.reference(); ref.Held() {
		if releaseErr := k.system.releaseFilter(ref); releaseErr != nil {
			log.Println("system DNS: release the pf reference:", releaseErr)
		}
		k.own.setReference(pfctl.Reference{})
	}
	return err
}

// guardRedirect: another program may empty the anchor or switch pf off, and then the whole system is without DNS.
func (k *keeper) guardRedirect(era int) {
	ticker := time.NewTicker(redirectChecks)
	defer ticker.Stop()
	for range ticker.C {
		if !k.checkRedirect(era) {
			return
		}
	}
}

func (k *keeper) checkRedirect(era int) (goOn bool) {
	k.mu.Lock()
	defer k.mu.Unlock()
	if era != k.era || !k.own.Redirect {
		return false
	}
	err := k.repairRedirect()
	if err != nil && !k.redirectBroken {
		log.Println("system DNS: restore the pf redirect:", err)
	}
	k.redirectBroken = err != nil
	return true
}

func (k *keeper) repairRedirect() error {
	enabled, err := k.system.filterEnabled()
	if err != nil {
		return err
	}
	if !enabled {
		// Switching pf off has also taken our old reference away.
		before := k.own.reference()
		err = k.holdFilter()
		if k.own.reference() != before {
			_ = k.save()
		}
		if err != nil {
			return err
		}
	}
	loaded, err := k.system.redirectLoaded()
	if err != nil || loaded {
		return err
	}
	return k.system.loadRedirect(k.port)
}
