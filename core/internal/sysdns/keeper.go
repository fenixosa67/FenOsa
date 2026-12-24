// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"errors"
	"fmt"
	"log"
	"maps"
	"slices"
	"strings"
	"sync"
	"time"

	"FenOsaCore/internal/pfctl"

	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/x/list"
)

// failedMarker is what FenOsa's window looks for in the core's output (kCoreSupervisorDnsRestoreMarker).
const failedMarker = "The system DNS could not be restored on: "

const (
	putBackTries   = 3
	putBackPause   = 500 * time.Millisecond
	firstRetry     = 5 * time.Second
	longestRetry   = time.Minute
	redirectChecks = 10 * time.Second
)

// keeper changes the settings and remembers what it changed. Its methods with a small job expect mu to be held.
type keeper struct {
	system system

	mu  sync.Mutex
	own record // empty, with PID 0, while nothing is changed
	// era counts the calls of prepare, apply and release. Work in the background belongs to one era and ends with it.
	era     int
	monitor tun.DefaultInterfaceMonitor
	watcher *list.Element[tun.DefaultInterfaceUpdateCallback]
	// port is where sing-box shall listen: behind the redirect, or 53 when there can be no redirect.
	port           uint16
	redirectBroken bool
}

func (k *keeper) prepare() error {
	k.mu.Lock()
	defer k.mu.Unlock()
	k.era++
	leftovers := k.replay()
	k.own.PID = k.system.pid()
	// Decided once and before anything changes: an address that was there already is not ours to remove.
	k.own.Alias = k.own.Alias || !k.system.hasAlias()
	for service, servers := range leftovers {
		k.own.remember(service, servers)
	}
	if err := k.save(); err != nil {
		return err
	}
	if k.own.Alias && !k.system.hasAlias() {
		if err := k.system.addAlias(); err != nil {
			return err
		}
	}
	port, err := k.redirect()
	if err != nil {
		log.Println("system DNS: listening on port 53 itself, so macOS Internet Sharing's DNS proxy cannot start:", err)
		complain(k.dropRedirect())
		k.port = 53
		return k.system.canListen()
	}
	k.port = port
	return nil
}

func (k *keeper) adjustInbound(options *option.Options) {
	k.mu.Lock()
	port := k.port
	k.mu.Unlock()
	if port == 0 {
		return
	}
	for _, inbound := range options.Inbounds {
		if inbound.Tag != InboundTag {
			continue
		}
		if wrapper, ok := inbound.Options.(option.ListenOptionsWrapper); ok {
			listen := wrapper.TakeListenOptions()
			listen.ListenPort = port
			wrapper.ReplaceListenOptions(listen)
		}
	}
}

func (k *keeper) apply(monitor tun.DefaultInterfaceMonitor) error {
	k.mu.Lock()
	defer k.mu.Unlock()
	if k.own.PID == 0 {
		return errors.New("not prepared")
	}
	k.era++
	era := k.era
	k.monitor = monitor
	k.watcher = monitor.RegisterCallback(func(*control.Interface, int) {
		// networksetup is slow, and the monitor has others to tell.
		go k.follow(era)
	})
	if k.own.Redirect {
		go k.guardRedirect(era)
	}
	// All of them: what a service left over from a failed release has at the moment is unknown.
	return k.pointServices(true)
}

func (k *keeper) follow(era int) {
	k.mu.Lock()
	defer k.mu.Unlock()
	if era == k.era {
		complain(k.pointServices(false))
	}
}

// pointServices takes every service with a device, not just the one in use, so that a change of the interface never
// meets a service with its own server. Yet only a failure with the one in use is an error.
func (k *keeper) pointServices(again bool) error {
	services, err := k.system.services()
	if err != nil {
		return err
	}
	inUse := ""
	if current := k.monitor.DefaultInterface(); current != nil {
		inUse = current.Name
	}
	found := inUse == ""
	var failure error
	for _, service := range services {
		if service.device == "" {
			continue
		}
		found = found || service.device == inUse
		if _, done := k.own.Services[service.name]; done && !again {
			continue
		}
		if err = k.point(service.name); err == nil {
			continue
		}
		if service.device == inUse {
			failure = err
		} else {
			log.Println("system DNS: point", service.name+":", err)
		}
	}
	if failure == nil && !found {
		return fmt.Errorf("no network service uses %s", inUse)
	}
	return failure
}

func (k *keeper) point(service string) error {
	if _, known := k.own.Services[service]; !known {
		servers, err := k.system.servers(service)
		if err != nil {
			return err
		}
		// Only a core sets this, and what dead cores left has been put back already. Taken for the user's own setting,
		// it would leave the service without DNS for good.
		if slices.Equal(servers, []string{Address}) {
			servers = nil
		}
		k.own.remember(service, servers)
		if err = k.save(); err != nil {
			delete(k.own.Services, service)
			return err
		}
	}
	return k.system.setServers(service, []string{Address})
}

func (k *keeper) release() {
	k.mu.Lock()
	defer k.mu.Unlock()
	k.era++
	if k.monitor != nil && k.watcher != nil {
		k.monitor.UnregisterCallback(k.watcher)
	}
	k.monitor, k.watcher = nil, nil
	k.port = 0
	if k.own.PID == 0 {
		return
	}
	err := k.undo()
	if err == nil {
		return
	}
	complain(err)
	if len(k.own.Services) > 0 {
		fmt.Println(failedMarker + strings.Join(slices.Sorted(maps.Keys(k.own.Services)), ", "))
	}
	go k.keepTrying(k.era)
}

// undo keeps the record under our pid while something is left in it, so that the next core goes on after our end.
func (k *keeper) undo() error {
	var failures []error
	for _, service := range slices.Sorted(maps.Keys(k.own.Services)) {
		if err := k.undoService(service); err != nil {
			failures = append(failures, E.Cause(err, "restore ", service))
		}
	}
	if err := k.dropRedirect(); err != nil {
		failures = append(failures, err)
	}
	if k.own.Alias {
		k.dropAlias()
		k.own.Alias = false
	}
	if k.own.settled() {
		k.own = record{}
		complain(k.forget())
		return nil
	}
	if err := k.save(); err != nil {
		failures = append(failures, err)
	}
	return E.Errors(failures...)
}

func (k *keeper) undoService(service string) error {
	var err error
	for try := range putBackTries {
		if try > 0 {
			time.Sleep(putBackPause)
		}
		if err = k.putBack(service, k.own.Services[service]); err == nil {
			delete(k.own.Services, service)
			complain(k.save())
			return nil
		}
	}
	return err
}

// putBack goes by what the system says afterwards. networksetup may report success for a change it did not keep, and a
// service that never got our address still has the right servers, even when setting them fails too.
func (k *keeper) putBack(service string, servers []string) error {
	setErr := k.system.setServers(service, servers)
	current, err := k.system.servers(service)
	switch {
	case err == nil && slices.Equal(current, servers):
		return nil
	case setErr != nil:
		return setErr
	case err != nil:
		return err
	}
	return fmt.Errorf("the servers read back as [%s]", strings.Join(current, " "))
}

// keepTrying goes on until everything is back or the services belong to a new Tun.
func (k *keeper) keepTrying(era int) {
	for pause := firstRetry; ; pause = min(2*pause, longestRetry) {
		time.Sleep(pause)
		if k.tryAgain(era) {
			return
		}
	}
}

func (k *keeper) tryAgain(era int) (over bool) {
	k.mu.Lock()
	defer k.mu.Unlock()
	if era != k.era || k.own.PID == 0 {
		return true
	}
	k.dropVanished()
	if k.undo() != nil {
		return false
	}
	log.Println("system DNS: restored")
	return true
}

// dropVanished gives up on services that were deleted or renamed in the meantime.
func (k *keeper) dropVanished() {
	services, err := k.system.services()
	if err != nil {
		return
	}
	for name := range k.own.Services {
		if !slices.ContainsFunc(services, func(s service) bool { return s.name == name }) {
			log.Println("system DNS:", name, "no longer exists, so its DNS servers are not restored")
			delete(k.own.Services, name)
		}
	}
}

func (k *keeper) restoreStale() {
	k.mu.Lock()
	defer k.mu.Unlock()
	k.replay()
}

// replay undoes the record of a dead core and returns the services where that failed.
func (k *keeper) replay() (left map[string][]string) {
	complain(k.system.exclusively(func() error {
		stored, err := k.system.readRecord()
		if err != nil || stored.PID == k.system.pid() || k.system.alive(stored.PID) {
			return nil
		}
		for _, service := range slices.Sorted(maps.Keys(stored.Services)) {
			if err = k.putBack(service, stored.Services[service]); err != nil {
				log.Println("system DNS: restore", service+":", err)
				continue
			}
			delete(stored.Services, service)
		}
		if stored.Redirect {
			err = k.system.flushRedirect()
			complain(err)
			stored.Redirect = err != nil
		}
		if ref := stored.reference(); ref.Held() {
			// After a restart of the computer the reference is gone anyway.
			_ = k.system.releaseFilter(ref)
			stored.setReference(pfctl.Reference{})
		}
		if stored.Alias {
			k.dropAlias()
			stored.Alias = false
		}
		if stored.settled() {
			return k.system.removeRecord()
		}
		left = stored.Services
		return k.system.writeRecord(stored)
	}))
	return left
}

func (k *keeper) save() error {
	return k.system.exclusively(func() error { return k.system.writeRecord(k.own) })
}

// forget leaves the file alone when another core has written its own record there since.
func (k *keeper) forget() error {
	return k.system.exclusively(func() error {
		if stored, err := k.system.readRecord(); err != nil || stored.PID != k.system.pid() {
			return nil
		}
		return k.system.removeRecord()
	})
}

func (k *keeper) dropAlias() {
	if !k.system.hasAlias() {
		return
	}
	if err := k.system.removeAlias(); err != nil {
		log.Println("system DNS: remove the loopback alias:", err)
	}
}

func complain(err error) {
	if err != nil {
		log.Println("system DNS:", err)
	}
}
