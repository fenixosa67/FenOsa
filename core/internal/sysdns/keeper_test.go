// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"encoding/json"
	"errors"
	"io"
	"log"
	"os"
	"slices"
	"strings"
	"testing"
	"testing/synctest"
	"time"

	"FenOsaCore/internal/pfctl"

	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
	"github.com/sagernet/sing/common/x/list"
)

// computer is a Mac that exists only in memory.
type computer struct {
	t        *testing.T
	myPID    int
	running  []int
	list     []service
	dns      map[string][]string
	alias    bool
	filterOn bool
	rule     string
	disk     []byte
	// broken holds the names of the methods that fail at the moment, and "set <service>" for a single service.
	broken map[string]bool
}

var errBroken = errors.New("broken")

func newComputer(t *testing.T) *computer {
	return &computer{
		t: t, myPID: 100, broken: map[string]bool{},
		list: []service{{"Wi-Fi", "en0"}, {"Ethernet", "en1"}, {"Other VPN", ""}},
		dns:  map[string][]string{"Wi-Fi": {"192.0.2.1", "192.0.2.2"}, "Ethernet": nil, "Other VPN": {"192.0.2.9"}},
	}
}

func (c *computer) fail(name string) error {
	if c.broken[name] {
		return errBroken
	}
	return nil
}

func (c *computer) pid() int           { return c.myPID }
func (c *computer) alive(pid int) bool { return slices.Contains(c.running, pid) }

func (c *computer) services() ([]service, error) { return slices.Clone(c.list), c.fail("services") }

func (c *computer) servers(name string) ([]string, error) { return c.dns[name], c.fail("servers") }

// setServers also checks the promise that everything is on disk before it happens.
func (c *computer) setServers(name string, servers []string) error {
	if err := c.fail("set " + name); err != nil {
		return err
	}
	if slices.Equal(servers, []string{Address}) {
		if stored, _ := c.readRecord(); stored.PID != c.myPID || !hasKey(stored.Services, name) {
			c.t.Errorf("%s was changed without a record of it: %s", name, c.disk)
		}
	}
	c.dns[name] = servers
	return nil
}

func hasKey(services map[string][]string, name string) bool {
	_, found := services[name]
	return found
}

func (c *computer) hasAlias() bool { return c.alias }

func (c *computer) addAlias() error {
	if stored, _ := c.readRecord(); !stored.Alias {
		c.t.Error("the address was added without a record of it")
	}
	c.alias = true
	return c.fail("addAlias")
}

func (c *computer) removeAlias() error { c.alias = false; return nil }
func (c *computer) canListen() error   { return c.fail("canListen") }

func (c *computer) reserve() (target, error) { return place{c}, c.fail("reserve") }

func (c *computer) enableFilter() (pfctl.Reference, error) {
	c.filterOn = true
	return pfctl.Reference{Token: "11", PID: "22"}, c.fail("enableFilter")
}

func (c *computer) filterEnabled() (bool, error) { return c.filterOn, nil }

func (c *computer) releaseFilter(ref pfctl.Reference) error {
	if ref.Token != "11" || ref.PID != "22" {
		c.t.Errorf("released %+v", ref)
	}
	c.filterOn = false
	return nil
}

func (c *computer) loadRedirect(port uint16) error {
	if stored, _ := c.readRecord(); !stored.Redirect || stored.Token != "11" {
		c.t.Error("the redirect was loaded without a record of it")
	}
	c.rule = redirectRule(port)
	return c.fail("loadRedirect")
}

func (c *computer) redirectLoaded() (bool, error)       { return c.rule != "", nil }
func (c *computer) flushRedirect() error                { c.rule = ""; return c.fail("flushRedirect") }
func (c *computer) exclusively(work func() error) error { return work() }
func (c *computer) removeRecord() error                 { c.disk = nil; return nil }

func (c *computer) readRecord() (record, error) {
	var stored record
	if c.disk == nil {
		return stored, os.ErrNotExist
	}
	return stored, json.Unmarshal(c.disk, &stored)
}

func (c *computer) writeRecord(r record) (err error) {
	if err = c.fail("writeRecord"); err == nil {
		c.disk, err = json.Marshal(r)
	}
	return err
}

type place struct{ *computer }

func (p place) port() uint16 { return 5300 }
func (p place) check() error { return p.fail("check") }
func (p place) close()       {}

// watch is sing-box's monitor of the default interface.
type watch struct {
	tun.DefaultInterfaceMonitor
	name      string
	callbacks list.List[tun.DefaultInterfaceUpdateCallback]
}

func (w *watch) DefaultInterface() *control.Interface {
	if w.name == "" {
		return nil
	}
	return &control.Interface{Name: w.name}
}

func (w *watch) RegisterCallback(call tun.DefaultInterfaceUpdateCallback) *list.Element[tun.DefaultInterfaceUpdateCallback] {
	return w.callbacks.PushBack(call)
}

func (w *watch) UnregisterCallback(element *list.Element[tun.DefaultInterfaceUpdateCallback]) {
	w.callbacks.Remove(element)
}

func (w *watch) moveTo(name string) {
	w.name = name
	for element := w.callbacks.Front(); element != nil; element = element.Next() {
		element.Value(nil, 0)
	}
}

func (c *computer) expect(when string, wifi, ethernet []string) {
	c.t.Helper()
	if !slices.Equal(c.dns["Wi-Fi"], wifi) || !slices.Equal(c.dns["Ethernet"], ethernet) ||
		!slices.Equal(c.dns["Other VPN"], []string{"192.0.2.9"}) {
		c.t.Errorf("%s: %q", when, c.dns)
	}
}

func (c *computer) expectClean(when string) {
	c.t.Helper()
	c.expect(when, []string{"192.0.2.1", "192.0.2.2"}, nil)
	if c.alias || c.rule != "" || c.filterOn || c.disk != nil {
		c.t.Errorf("%s: alias %t, rule %q, filter %t, record %s", when, c.alias, c.rule, c.filterOn, c.disk)
	}
}

var ours = []string{Address}

func quiet(t *testing.T) *strings.Builder {
	var logged strings.Builder
	log.SetOutput(&logged)
	t.Cleanup(func() { log.SetOutput(os.Stderr) })
	return &logged
}

func printed(t *testing.T, run func()) string {
	t.Helper()
	read, write, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	stdout := os.Stdout
	os.Stdout = write
	run()
	os.Stdout = stdout
	write.Close()
	text, _ := io.ReadAll(read)
	return string(text)
}

// bubble runs a test in made-up time, and leaves the background work the time to notice that it is over.
func bubble(t *testing.T, test func(t *testing.T)) {
	synctest.Test(t, func(t *testing.T) {
		test(t)
		time.Sleep(2 * redirectChecks)
	})
}

func start(t *testing.T, mac *computer) (*keeper, *watch) {
	t.Helper()
	k := &keeper{system: mac}
	if err := k.prepare(); err != nil {
		t.Fatal(err)
	}
	monitor := &watch{name: "en0"}
	if err := k.apply(monitor); err != nil {
		t.Fatal(err)
	}
	return k, monitor
}

func TestThereAndBack(t *testing.T) {
	quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		k, monitor := start(t, mac)
		mac.expect("applied", ours, ours)
		if !mac.alias || k.port != 5300 || mac.rule == "" {
			t.Errorf("alias %t, port %d, rule %q", mac.alias, k.port, mac.rule)
		}

		mac.list = append(mac.list, service{"Dock", "en7"})
		mac.dns["Dock"] = []string{"192.0.2.7"}
		monitor.moveTo("en7")
		synctest.Wait()
		if !slices.Equal(mac.dns["Dock"], ours) {
			t.Errorf("the new service has %q", mac.dns["Dock"])
		}

		k.release()
		if !slices.Equal(mac.dns["Dock"], []string{"192.0.2.7"}) || monitor.callbacks.Len() != 0 {
			t.Errorf("the new service has %q, %d callbacks", mac.dns["Dock"], monitor.callbacks.Len())
		}
		mac.expectClean("released")
		k.release()
		mac.expectClean("released twice")
	})
}

func TestForeignAliasStays(t *testing.T) {
	quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		mac.alias = true
		k, _ := start(t, mac)
		k.release()
		if !mac.alias {
			t.Error("somebody else's address was removed")
		}
	})
}

func TestWithoutRedirect(t *testing.T) {
	for _, broken := range []string{"reserve", "enableFilter", "loadRedirect", "check"} {
		t.Run(broken, func(t *testing.T) {
			quiet(t)
			bubble(t, func(t *testing.T) {
				mac := newComputer(t)
				mac.broken[broken] = true
				k, _ := start(t, mac)
				if k.port != 53 || mac.rule != "" || mac.filterOn {
					t.Errorf("port %d, rule %q, filter %t", k.port, mac.rule, mac.filterOn)
				}
				k.release()
				mac.expectClean("released")
				mac.broken["canListen"] = true
				if err := k.prepare(); !errors.Is(err, errBroken) {
					t.Errorf("port 53 is taken, but prepare says %v", err)
				}
				k.release()
				mac.expectClean("given up")
			})
		})
	}
}

func TestReleaseIsRepeated(t *testing.T) {
	logged := quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		k, _ := start(t, mac)
		mac.broken["set Wi-Fi"], mac.broken["set Ethernet"] = true, true
		output := printed(t, k.release)
		if output != "The system DNS could not be restored on: Ethernet, Wi-Fi\n" {
			t.Errorf("printed %q", output)
		}
		if stored, _ := mac.readRecord(); stored.PID != mac.myPID || len(stored.Services) != 2 {
			t.Errorf("record %s", mac.disk)
		}
		mac.list = mac.list[:1] // Ethernet is gone for good
		mac.dns["Ethernet"] = nil
		mac.broken["set Wi-Fi"] = false
		time.Sleep(firstRetry + 10*time.Second)
		synctest.Wait()
		mac.expectClean("after the retry")
		if !strings.HasSuffix(logged.String(), "system DNS: restored\n") {
			t.Errorf("log: %s", logged)
		}
	})
}

func TestNewTunEndsTheRetries(t *testing.T) {
	quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		k, _ := start(t, mac)
		mac.broken["set Wi-Fi"] = true
		_ = printed(t, k.release)
		mac.broken["set Wi-Fi"] = false
		if err := k.prepare(); err != nil {
			t.Fatal(err)
		}
		if err := k.apply(&watch{name: "en0"}); err != nil {
			t.Fatal(err)
		}
		time.Sleep(5 * time.Minute)
		mac.expect("the retry is over", ours, ours)
		k.release()
		mac.expectClean("released")
	})
}

func TestDeadCore(t *testing.T) {
	quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		dead, _ := start(t, mac)
		dead.era++ // it does nothing any more
		mac.myPID, mac.running = 200, []int{100}
		next := &keeper{system: mac}
		next.restoreStale()
		mac.expect("the other core is alive", ours, ours)

		mac.running = nil
		mac.broken["set Wi-Fi"] = true
		next.restoreStale()
		mac.expect("one service failed", ours, nil)
		if stored, _ := mac.readRecord(); len(stored.Services) != 1 || stored.Alias || stored.Redirect || stored.Token != "" {
			t.Errorf("record %s", mac.disk)
		}

		// The next core takes the service over together with its old servers.
		mac.broken["set Wi-Fi"] = true
		if err := next.prepare(); err != nil {
			t.Fatal(err)
		}
		mac.broken["set Wi-Fi"] = false
		if err := next.apply(&watch{}); err != nil {
			t.Fatal(err)
		}
		mac.expect("applied again", ours, ours)
		next.release()
		mac.expectClean("released")
	})
}

func TestRedirectIsRepaired(t *testing.T) {
	quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		k, _ := start(t, mac)
		mac.rule, mac.filterOn = "", false
		time.Sleep(redirectChecks + time.Second)
		synctest.Wait()
		if mac.rule != redirectRule(5300) || !mac.filterOn {
			t.Errorf("rule %q, filter %t", mac.rule, mac.filterOn)
		}
		k.release()
		time.Sleep(redirectChecks + time.Second)
		mac.expectClean("released")
	})
}

func TestApplyErrors(t *testing.T) {
	logged := quiet(t)
	bubble(t, func(t *testing.T) {
		mac := newComputer(t)
		k := &keeper{system: mac}
		if err := k.apply(&watch{}); err == nil || err.Error() != "not prepared" {
			t.Errorf("got %v", err)
		}
		tests := []struct{ inUse, broken, err string }{
			{"en0", "set Wi-Fi", "broken"},
			{"en1", "set Wi-Fi", ""},
			{"en9", "", "no network service uses en9"},
			{"", "", ""},
			{"en0", "services", "broken"},
		}
		for _, test := range tests {
			if err := k.prepare(); err != nil {
				t.Fatal(err)
			}
			mac.broken[test.broken] = true
			err := k.apply(&watch{name: test.inUse})
			if text := errorText(err); text != test.err {
				t.Errorf("%+v: got %q", test, text)
			}
			mac.broken[test.broken] = false
			k.release()
			mac.expectClean("released")
		}
	})
	if !strings.Contains(logged.String(), "system DNS: point Wi-Fi: broken") {
		t.Errorf("log: %s", logged)
	}
}

func errorText(err error) string {
	if err == nil {
		return ""
	}
	return err.Error()
}

func TestAdjustInbound(t *testing.T) {
	mixed := func(tag string) option.Inbound {
		return option.Inbound{Tag: tag, Options: &option.HTTPMixedInboundOptions{
			ListenOptions: option.ListenOptions{ListenPort: 53},
		}}
	}
	port := func(inbound option.Inbound) uint16 {
		return inbound.Options.(*option.HTTPMixedInboundOptions).ListenPort
	}
	options := &option.Options{Inbounds: []option.Inbound{mixed("other"), mixed(InboundTag)}}
	k := &keeper{}
	k.adjustInbound(options)
	if port(options.Inbounds[1]) != 53 {
		t.Error("changed without a port")
	}
	k.port = 5300
	k.adjustInbound(options)
	if port(options.Inbounds[0]) != 53 || port(options.Inbounds[1]) != 5300 {
		t.Errorf("ports %d, %d", port(options.Inbounds[0]), port(options.Inbounds[1]))
	}
}
