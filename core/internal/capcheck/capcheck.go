// FenOsa · 2026-12-23 · GPL-3.0

// Package capcheck tells what the core itself is allowed to do. A core that is setuid root or carries file capabilities
// has rights that the window starting it does not have, so the window must ask instead of looking at its own.
package capcheck

import (
	"encoding/json"
	"io"
	"os"
)

// Rights is the part of the report the window also asks for over the channel. Nil means "this system cannot tell".
type Rights struct {
	TunDevice  *bool  `json:"tun_device"`
	NetAdmin   *bool  `json:"net_admin"`
	KillSwitch *bool  `json:"kill_switch_privilege"`
	Detail     string `json:"detail"`
}

// line is what FenOsaCore --check prints; the preflight of the headless mode reads it.
type line struct {
	Rights
	Euid          int    `json:"euid"`
	Ruid          int    `json:"ruid"`
	Setuid        bool   `json:"setuid"`
	Kernel        string `json:"kernel"`
	Nftables      *bool  `json:"nftables"`
	NftablesError string `json:"nftables_error"`
}

// Print writes the report as one JSON object on one line.
func Print(w io.Writer) error {
	usable, problem := nftablesUsable()
	encoder := json.NewEncoder(w)
	encoder.SetEscapeHTML(false)
	return encoder.Encode(line{
		Rights:        Current(),
		Euid:          os.Geteuid(),
		Ruid:          os.Getuid(),
		Setuid:        runsSetuidFile(),
		Kernel:        kernelRelease(),
		Nftables:      usable,
		NftablesError: problem,
	})
}

func runsSetuidFile() bool {
	self, err := os.Executable()
	if err != nil {
		return false
	}
	info, err := os.Stat(self)
	return err == nil && info.Mode()&os.ModeSetuid != 0
}

func known(value bool) *bool { return &value }
