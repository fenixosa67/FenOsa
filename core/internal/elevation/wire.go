// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"strings"
)

// The stub and the elevated copy may come from different versions of FenOsa: after an update the new stub asks the old
// copy to replace itself. So the format below must stay, and a change needs another version number.
const protocolVersion = 1

// request is the first line that the stub sends. Handles are numbers of the stub's own table; 0 means "none".
type request struct {
	Version int               `json:"v"`
	Mode    Mode              `json:"mode"`
	Window  int               `json:"gui_pid"`
	Stdin   uint64            `json:"stdin"`
	Stdout  uint64            `json:"stdout"`
	Stderr  uint64            `json:"stderr"`
	Job     uint64            `json:"job"`
	Folder  string            `json:"cwd"`
	Env     map[string]string `json:"env"`
}

func (r *request) line() (string, error) {
	text, err := json.Marshal(r)
	return string(text), err
}

func parseRequest(line string) (*request, error) {
	r := &request{}
	if err := json.Unmarshal([]byte(line), r); err != nil {
		return nil, fmt.Errorf("invalid request: %w", err)
	}
	knownMode := r.Mode == ModeCore || r.Mode == ModeGuard || r.Mode == ModeRenew
	if r.Version != protocolVersion || !knownMode || r.Window <= 0 || r.Job == 0 {
		return nil, fmt.Errorf("unsupported request (version %d, mode %q)", r.Version, r.Mode)
	}
	return r, nil
}

// grant is the task's own argument.
type grant struct {
	Core   string `json:"core"`
	Window string `json:"gui"`
}

func parseGrant(argument string) (grant, error) {
	var g grant
	text, err := base64.RawURLEncoding.DecodeString(argument)
	if err != nil {
		return g, err
	}
	if err = json.Unmarshal(text, &g); err != nil {
		return g, err
	}
	if g.Core == "" || g.Window == "" {
		return g, errors.New("incomplete grant")
	}
	return g, nil
}

// address is how the elevated copy finds the stub: the argument given with each start of the task.
type address struct {
	stub    uint32
	request uint64 // the stub's handles
	reply   uint64
}

func (a address) String() string { return fmt.Sprintf("%d:%d:%d", a.stub, a.request, a.reply) }

func parseAddress(argument string) (address, error) {
	fields := strings.Split(argument, ":")
	if len(fields) != 3 {
		return address{}, errors.New("malformed arg0")
	}
	stub, err := strconv.ParseUint(fields[0], 10, 32)
	if err != nil {
		return address{}, err
	}
	request, err := strconv.ParseUint(fields[1], 10, 64)
	if err != nil {
		return address{}, err
	}
	reply, err := strconv.ParseUint(fields[2], 10, 64)
	if err != nil {
		return address{}, err
	}
	return address{stub: uint32(stub), request: request, reply: reply}, nil
}

// The other lines of the conversation.
const (
	failedPrefix  = "ERR "
	readyWord     = "OK"
	channelPrefix = "PIPE "
	channelTaken  = "PIPE-OK"
)

func failedLine(err error) string { return failedPrefix + oneLine(err.Error()) }

// readyLine: process is the copy's own handle, made valid in the stub.
func readyLine(pid int, process uint64) string {
	return fmt.Sprintf("%s %d %d", readyWord, pid, process)
}

func parseReady(line string) (pid uint32, process uint64, err error) {
	fields := strings.Fields(line)
	if len(fields) == 3 && fields[0] == readyWord {
		number, pidErr := strconv.ParseUint(fields[1], 10, 32)
		handle, handleErr := strconv.ParseUint(fields[2], 10, 64)
		if pidErr == nil && handleErr == nil {
			return uint32(number), handle, nil
		}
	}
	return 0, 0, fmt.Errorf("unexpected answer from the elevated core: %q", line)
}

func channelLine(pipe uint64) string { return channelPrefix + strconv.FormatUint(pipe, 10) }

func parseChannel(line string) (uint64, error) {
	number, found := strings.CutPrefix(line, channelPrefix)
	pipe, err := strconv.ParseUint(number, 10, 64)
	if !found || err != nil {
		return 0, fmt.Errorf("unexpected hand-off %q", line)
	}
	return pipe, nil
}

func oneLine(text string) string {
	return strings.NewReplacer("\r", " ", "\n", " ").Replace(text)
}

// passes names the variables that the elevated copy takes from the stub. The rest of its environment comes from the
// task scheduler, so the stub cannot slip it a PATH.
func passes(variable string) bool {
	variable = strings.ToUpper(variable)
	switch variable {
	case "FENOSA_CORE_SOCKET", "FENOSA_CORE_DEBUG", "FENOSA_GUARD", "GOTRACEBACK", "XRAY_LOCATION_ASSET":
		return true
	}
	return strings.HasPrefix(variable, "XRAY_") || strings.HasPrefix(variable, "ENABLE_DEPRECATED_")
}

func passing(environment []string) map[string]string {
	kept := make(map[string]string)
	for _, entry := range environment {
		if name, value, found := strings.Cut(entry, "="); found && passes(name) {
			kept[name] = value
		}
	}
	return kept
}
