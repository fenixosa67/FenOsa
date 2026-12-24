// FenOsa · 2026-12-23 · GPL-3.0

package capcheck

import "fmt"

const tunDevice = "/dev/net/tun"

// linuxFacts is what was found out about a Linux core, before any judgement.
type linuxFacts struct {
	tunErr   error // why the Tun device could not be opened
	capsErr  error // why the capabilities could not be read
	netAdmin bool  // only meaningful without capsErr
	root     bool
}

// rights judges the facts. Detail names the first thing that is missing, in the order a user has to fix them.
func (f linuxFacts) rights() Rights {
	result := Rights{TunDevice: known(f.tunErr == nil)}
	var missing []string
	if f.tunErr != nil {
		missing = append(missing, fmt.Sprintf("cannot open %s: %v", tunDevice, f.tunErr))
	}
	if f.capsErr != nil {
		missing = append(missing, fmt.Sprintf("cannot read the core's capabilities: %v", f.capsErr))
	} else {
		result.NetAdmin = known(f.netAdmin)
		if !f.netAdmin {
			missing = append(missing, "the core does not have CAP_NET_ADMIN")
		}
	}
	if f.root {
		// A container can take the capability away from root as well.
		result.KillSwitch = result.NetAdmin
	} else {
		result.KillSwitch = known(false)
		missing = append(missing,
			"the kill switch needs the core to run as root (a setuid-root core); capabilities alone are not enough")
	}
	if len(missing) > 0 {
		result.Detail = missing[0]
	}
	return result
}

// darwinRights: on macOS only root counts.
func darwinRights(root bool) Rights {
	result := Rights{KillSwitch: known(root)}
	if !root {
		result.Detail = "the kill switch needs the core to run as root (a setuid-root core)"
	}
	return result
}

// containsAll reads a set of capabilities: the one with number n is bit n.
func containsAll(held uint64, wanted []uint) bool {
	for _, capability := range wanted {
		if held>>capability&1 == 0 {
			return false
		}
	}
	return true
}
