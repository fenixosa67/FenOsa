// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"encoding/json"
	"net/netip"
	"path/filepath"
	"regexp"
	"runtime"
	"slices"
	"strings"
)

// The longest names that Linux takes for an interface. The bridge gets a number appended.
const (
	longestTunName    = 15
	longestBridgeName = 12
)

// interfaceName keeps a name from saying anything else in the rules it goes into.
var interfaceName = regexp.MustCompile(`^[A-Za-z0-9._-]*$`)

// message is the line of JSON that the window sends first.
type message struct {
	AllowLAN   bool     `json:"allow_lan"`
	TunName    string   `json:"tun_name"`
	TunCIDRs   []string `json:"tun_cidrs"`
	ExtraPaths []string `json:"extra_paths"`
	BridgeName string   `json:"bridge_name"`
	APIPort    uint16   `json:"api_port"`
	KeepStates bool     `json:"keep_states"`
}

type settings struct {
	allowLAN    bool
	tunName     string
	tunPrefixes []netip.Prefix
	// programs are allowed on Windows like FenOsa itself.
	programs   []string
	bridgeName string
	// apiPort is where FenOsa's API listens, or 0. Answers to those who connect to it pass.
	apiPort uint16
	// keepStates is set when this guard takes over from one that is still blocking. macOS then keeps its connections.
	keepStates bool
}

func readSettings(line string) (*settings, error) {
	var sent message
	if err := json.Unmarshal([]byte(line), &sent); err != nil {
		return nil, fail(codeConfig, "invalid configuration: %v", err)
	}
	if !validName(sent.TunName, longestTunName) {
		return nil, fail(codeConfig, "invalid tun name %q", sent.TunName)
	}
	if !validName(sent.BridgeName, longestBridgeName) {
		return nil, fail(codeConfig, "invalid bridge name %q", sent.BridgeName)
	}
	prefixes, err := tunPrefixes(sent.TunCIDRs)
	if err != nil {
		return nil, err
	}
	return &settings{
		allowLAN:    sent.AllowLAN,
		tunName:     sent.TunName,
		tunPrefixes: prefixes,
		programs:    absolutePaths(sent.ExtraPaths),
		bridgeName:  sent.BridgeName,
		apiPort:     sent.APIPort,
		keepStates:  sent.KeepStates,
	}, nil
}

func validName(name string, longest int) bool {
	return len(name) <= longest && interfaceName.MatchString(name)
}

func tunPrefixes(texts []string) ([]netip.Prefix, error) {
	var prefixes []netip.Prefix
	for _, text := range texts {
		trimmed := strings.TrimSpace(text)
		if trimmed == "" {
			continue
		}
		prefix, err := netip.ParsePrefix(trimmed)
		if err != nil {
			return nil, fail(codeConfig, "invalid tun address %q", text)
		}
		prefixes = append(prefixes, prefix)
	}
	return prefixes, nil
}

// absolutePaths leaves relative paths out: they would mean something else for this process than for the window.
func absolutePaths(paths []string) []string {
	var absolute []string
	for _, path := range paths {
		path = filepath.Clean(strings.TrimSpace(path))
		if filepath.IsAbs(path) && !containsPath(absolute, path) {
			absolute = append(absolute, path)
		}
	}
	return absolute
}

func containsPath(paths []string, path string) bool {
	return slices.ContainsFunc(paths, func(other string) bool {
		return other == path || runtime.GOOS == "windows" && strings.EqualFold(other, path)
	})
}

// permitted are programs that this process itself knows of.
var permitted []string

// PermitExecutable has the guard on Windows let a program through like its own. A guard with administrator rights runs
// from a protected copy of the core, while a core that had to go without them runs from the installation.
func PermitExecutable(path string) {
	path = filepath.Clean(path)
	if !containsPath(permitted, path) {
		permitted = append(permitted, path)
	}
}
