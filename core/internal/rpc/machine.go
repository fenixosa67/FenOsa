// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"
	"os"

	"FenOsaCore/gen"
	"FenOsaCore/internal/netmon"
	"FenOsaCore/internal/proclist"
)

// IsPrivileged tells whether this core may open a Tun and arm the kill switch. The process that answers is not always
// the one the window started, so its number is in the answer.
func (c *core) IsPrivileged(context.Context, *gen.EmptyReq) (*gen.IsPrivilegedResponse, error) {
	mayTun, rights := ownRights()
	return &gen.IsPrivilegedResponse{
		HasPrivilege:        &mayTun,
		TunDevice:           rights.TunDevice,
		NetAdmin:            rights.NetAdmin,
		KillSwitchPrivilege: rights.KillSwitch,
		Detail:              unlessEmpty(rights.Detail),
		CorePid:             count(os.Getpid()),
	}, nil
}

func (c *core) GetDefaultInterface(context.Context, *gen.EmptyReq) (*gen.GetDefaultInterfaceResponse, error) {
	network := netmon.DefaultInterface()
	if network == nil {
		return nil, errors.New("no default interface")
	}
	return &gen.GetDefaultInterfaceResponse{Name: &network.Name, Index: count(network.Index)}, nil
}

// ListProcesses can answer with a list and an error, when only a part of the programs could be read.
func (c *core) ListProcesses(context.Context, *gen.EmptyReq) (*gen.ListProcessesResponse, error) {
	running, err := proclist.List()
	answer := &gen.ListProcessesResponse{Error: unlessEmpty(textOf(err))}
	for _, entry := range running {
		answer.Processes = append(answer.Processes, &gen.ProcessEntry{
			Pid:     &entry.PID,
			Name:    &entry.Name,
			Path:    &entry.Path,
			Service: &entry.Service,
		})
	}
	return answer, nil
}
