// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"
	"fmt"
	"log"
	"runtime"
	"runtime/debug"
	"strings"
	"time"

	"FenOsaCore/gen"
	"FenOsaCore/internal/boxmain"
	"FenOsaCore/internal/limits"
	"FenOsaCore/internal/memory"
	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/process"
	"FenOsaCore/internal/sysdns"
	"FenOsaCore/internal/xray"

	"github.com/google/shlex"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
)

// closeLimit is after how long a closing box is reported as slow.
const closeLimit = 2 * time.Second

func (c *core) Start(_ context.Context, in *gen.LoadConfigReq) (*gen.ErrorResp, error) {
	c.lifecycle.Lock()
	defer c.lifecycle.Unlock()
	// Asked before anything is touched: a start that fails takes everything down, and the running box is not its own.
	if c.box.Load() != nil {
		return failure(errors.New("instance already started")), nil
	}
	if c.debug {
		log.Println("Start:", in.GetCoreConfig())
		if in.XrayConfig != nil {
			log.Println("Start Xray:", in.GetXrayConfig())
		}
	}
	memory.SetLimit(int(in.GetMemoryMib()))
	return failure(c.bringUp(in)), nil
}

// Stop also works without a box: whatever a lost one may have left, above all in the system's DNS, goes away.
func (c *core) Stop(context.Context, *gen.EmptyReq) (*gen.ErrorResp, error) {
	c.lifecycle.Lock()
	defer c.lifecycle.Unlock()
	c.takeDown()
	return failure(nil), nil
}

// bringUp starts the helpers first and the box last, because the box uses them from its first moment.
func (c *core) bringUp(in *gen.LoadConfigReq) error {
	complete := false
	defer func() {
		if !complete {
			c.takeDown()
		}
	}()

	if in.GetNeedExtraProcess() {
		if err := c.startExtra(in); err != nil {
			return err
		}
	}

	c.redirectMark.Store(redirectMarkOf([]byte(in.GetCoreConfig())))

	stack := new(xray.Stack)
	c.xray.Store(stack)
	if err := stack.Start(c.xrayOptions(in)); err != nil {
		return err
	}

	// If this fails, macOS would send every name past the Tun. So it is tried before there is a Tun.
	tunNeedsDNS := runtime.GOOS == "darwin" && in.GetTunIpv4Cidr() != ""
	if tunNeedsDNS {
		if err := sysdns.Prepare(); err != nil {
			return E.Cause(err, "set up the system DNS")
		}
	}

	next, err := c.createBox(in, stack, tunNeedsDNS)
	if err != nil {
		return err
	}
	c.publish(next)

	if tunNeedsDNS {
		if err := sysdns.Apply(next.Network().InterfaceMonitor()); err != nil {
			return E.Cause(err, "set the system DNS")
		}
	}
	if in.GetTunIpv4Cidr() != "" {
		c.stopWatching = watchForwarding(next.Network())
	}
	complete = true
	return nil
}

// takeDown undoes bringUp, also one that stopped half-way.
func (c *core) takeDown() {
	// First of all: the system must not ask a DNS server that is gone.
	sysdns.Release()
	if c.stopWatching != nil {
		c.stopWatching()
		c.stopWatching = nil
	}
	// Questions that come in from here on find no box, instead of one that is being closed.
	if last := c.publish(nil); last != nil {
		last.CloseWithTimeout(last.cancel, closeLimit, log.Println, true)
	}
	if c.extra != nil {
		c.extra.Stop()
		c.extra = nil
	}
	c.xray.Swap(nil).Close()
	// The rules that the mark is made for went away with the box.
	c.redirectMark.Store(0)
}

func (c *core) xrayOptions(in *gen.LoadConfigReq) xray.StackOptions {
	return xray.StackOptions{
		NeedXray:    in.GetNeedXray(),
		Config:      in.GetXrayConfig(),
		Lazy:        in.GetXrayLazyStart(),
		Idle:        time.Duration(in.GetXrayIdleSeconds()) * time.Second,
		FullConfigs: in.GetXrayFullConfigs(),
		FullIdle:    time.Duration(in.GetXrayFullIdleSeconds()) * time.Second,
		DNSStrategy: in.GetXrayOutboundDnsStrategy(),
		Egress:      c.egress,
	}
}

func (c *core) createBox(in *gen.LoadConfigReq, stack *xray.Stack, tunNeedsDNS bool) (*session, error) {
	var rules []option.Rule
	var routes probe.XrayProbeRoutes
	box, cancel, err := boxmain.Create([]byte(in.GetCoreConfig()), stack.PublishBoxContext, func(options *option.Options) {
		if options.Route != nil {
			rules = options.Route.Rules
		}
		if tunNeedsDNS {
			sysdns.AdjustInbound(options)
		}
		routes = probe.CollectXrayProbeRoutes(options, in.GetXrayConfig(), in.GetXrayFullConfigs())
	})
	if err != nil {
		return nil, err
	}
	routes.Register(box.Context())
	return c.newSession(box, cancel, rules, limits.Limits{
		TCP:  int(in.GetTcpConnections()),
		UDP:  int(in.GetUdpConnections()),
		Idle: time.Duration(in.GetConnectionIdleSeconds()) * time.Second,
	}), nil
}

func (c *core) startExtra(in *gen.LoadConfigReq) error {
	command, err := extraCommand(in)
	if err != nil {
		return err
	}
	c.extra, err = process.Start(command)
	return err
}

// extraCommand is the program that the profile wants to run beside the box. Its arguments name the place of its
// configuration file with %s.
func extraCommand(in *gen.LoadConfigReq) (process.Command, error) {
	args, err := shlex.Split(in.GetExtraProcessArgs())
	if err != nil {
		return process.Command{}, E.Cause(err, "Failed to parse args")
	}
	command := process.Command{Path: in.GetExtraProcessPath(), Args: args, Quiet: in.GetExtraNoOut()}
	if in.ExtraProcessConf == nil {
		return command, nil
	}
	path, scratch, err := process.WriteConfig(in.GetExtraProcessConf())
	if err != nil {
		return process.Command{}, E.Cause(err, "Failed to create extra.conf")
	}
	command.Scratch = scratch
	insertPath(args, path)
	return command, nil
}

// insertPath fills in the first argument that has a place for it.
func insertPath(args []string, path string) {
	for i, arg := range args {
		if strings.Contains(arg, "%s") {
			args[i] = strings.ReplaceAll(arg, "%s", path)
			return
		}
	}
}

// CheckConfig builds the box without starting it. Some broken configurations make the libraries panic; that is then the
// answer to the question, and no failure of the core.
func (c *core) CheckConfig(_ context.Context, in *gen.LoadConfigReq) (answer *gen.ErrorResp, _ error) {
	defer func() {
		if problem := recover(); problem != nil {
			log.Printf("CheckConfig panic: %v\n%s", problem, debug.Stack())
			answer = failure(fmt.Errorf("CheckConfig panic: %v", problem))
		}
	}()
	if in.GetNeedXray() {
		return failure(xray.CheckXrayConfig(in.GetXrayConfig())), nil
	}
	return failure(boxmain.Check([]byte(in.GetCoreConfig()))), nil
}
