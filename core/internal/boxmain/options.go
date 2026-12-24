// FenOsa · 2026-12-23 · GPL-3.0

package boxmain

import (
	"context"
	"strconv"
	"strings"

	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json"
)

const (
	tailscaleFolder = "tailscale"
	taildropFolder  = "Taildrop"
)

// readOptions reads a configuration and takes out what it must not decide: it may come from a stranger, and this
// process may have more rights than the user.
func readOptions(ctx context.Context, content []byte) (*option.Options, error) {
	options, err := json.UnmarshalExtendedContext[option.Options](ctx, content)
	if err != nil {
		return nil, E.Cause(err, "decode config at ", string(content))
	}
	for _, endpoint := range options.Endpoints {
		if tailscale, ok := endpoint.Options.(*option.TailscaleEndpointOptions); ok {
			keepInOurFolders(tailscale)
		}
	}
	if options.Experimental != nil {
		// These would open a debugging server and change the memory limits of the whole process.
		options.Experimental.Debug = nil
	}
	return &options, nil
}

// keepInOurFolders: otherwise a configuration could have Tailscale write to any folder.
func keepInOurFolders(tailscale *option.TailscaleEndpointOptions) {
	if !isProfileFolder(tailscale.StateDirectory) {
		tailscale.StateDirectory = tailscaleFolder
	}
	tailscale.TaildropDirectory = taildropFolder
}

// isProfileFolder accepts "tailscale/<profile number>" in its one plain spelling, which leaves no room for a way out of
// the folder.
func isProfileFolder(folder string) bool {
	text, found := strings.CutPrefix(folder, tailscaleFolder+"/")
	number, err := strconv.ParseUint(text, 10, 31)
	return found && err == nil && strconv.FormatUint(number, 10) == text
}
