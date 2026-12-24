// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"encoding/json"
	"runtime"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
)

// On Linux a Tun with auto_redirect catches the computer's connections with nftables rules. The box marks its own
// sockets, and the rules let marked ones pass. Whatever else the core sends out needs the same mark, or it lands in
// the Tun.

// redirectMarkOf reads the mark from a configuration; 0 means that nothing has to be marked.
func redirectMarkOf(config []byte) uint32 {
	if runtime.GOOS != "linux" {
		return 0
	}
	return configuredMark(config)
}

func configuredMark(config []byte) uint32 {
	var content struct {
		Inbounds []json.RawMessage `json:"inbounds"`
	}
	if json.Unmarshal(config, &content) != nil {
		return 0
	}
	for _, raw := range content.Inbounds {
		var inbound struct {
			Type     string        `json:"type"`
			Redirect bool          `json:"auto_redirect"`
			Mark     option.FwMark `json:"auto_redirect_output_mark"`
		}
		// One inbound that cannot be read says nothing about the others.
		if json.Unmarshal(raw, &inbound) != nil || inbound.Type != C.TypeTun || !inbound.Redirect {
			continue
		}
		if inbound.Mark == 0 {
			return tun.DefaultAutoRedirectOutputMark
		}
		return uint32(inbound.Mark)
	}
	return 0
}

// setMark makes a test box mark its sockets while the running box redirects. A box with a Tun looks after that itself,
// and sing-box refuses the two together.
func setMark(options *option.Options, mark uint32) {
	if mark == 0 {
		return
	}
	for _, inbound := range options.Inbounds {
		if inbound.Type == C.TypeTun {
			return
		}
	}
	if options.Route == nil {
		options.Route = new(option.RouteOptions)
	}
	if options.Route.DefaultMark == 0 {
		options.Route.DefaultMark = option.FwMark(mark)
	}
}
