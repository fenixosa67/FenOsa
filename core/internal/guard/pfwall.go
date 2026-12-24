// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"errors"
	"fmt"
	"io/fs"
	"log"
	"net/netip"
	"regexp"
	"slices"
	"strings"

	"FenOsaCore/internal/pfctl"
)

// pfPrefix begins the names of our anchors. The rules in /etc/pf.conf that every Mac has go through all anchors below
// com.apple in the order of their names, and "000" comes before Apple's own.
const pfPrefix = pfctl.RootAnchor + "/000.fenosa-guard."

var pfID = regexp.MustCompile(`^[0-9a-f]{8}$`)

const textPFGone = "pf was disabled or the kill switch rules were removed by another program"

// pfSystem is what the wall uses of macOS.
type pfSystem interface {
	root() bool
	// pfctl runs the program of that name and returns its output.
	pfctl(stdin []byte, args ...string) (string, error)
	enable() (pfctl.Reference, error)
	release(pfctl.Reference) error
	flush(anchor string) error
	newID() (string, error)
	// tuns lists the utun interfaces that have one of these addresses.
	tuns([]netip.Prefix) ([]string, error)
	// makeLock makes the lock file of a new guard, openLock opens that of another one.
	makeLock(id string) (pfLock, error)
	openLock(id string) (pfLock, error)
}

// pfLock is a file that a guard holds locked while it lives. The kernel lets go of the lock however the guard ends, so a
// lock that can be taken belongs to a dead one.
type pfLock interface {
	name() string
	// take does not wait. It returns errLockHeld while another process has the lock.
	take() error
	// exists is false when the file was deleted after it was opened.
	exists() bool
	write(string) error
	read() string
	remove() error
	close()
}

var errLockHeld = errors.New("held by another process")

// pfWall blocks with an anchor of pf, the packet filter of macOS. pf keeps the rules of a dead guard, so there is more to
// remember here than on the other systems: the next start has to find and clear them.
type pfWall struct {
	system   pfSystem
	settings *settings

	id        string
	lock      pfLock
	reference pfctl.Reference
	loaded    bool

	// Only followTun uses these two after raise.
	tuns []string
	lost bool
	// unsure is set while the last check did not come to a result.
	unsure bool
}

func (w *pfWall) anchor() string { return pfPrefix + w.id }

// raise takes the lock and notes the reference before it loads any rule. pf lists the anchor of a dead guard, and by its
// name the next start finds the file and the reference. A guard killed earlier leaves these two behind, but blocks nothing.
func (w *pfWall) raise(settings *settings) (warnings []string, err error) {
	w.settings = settings
	if err = w.sign(); err != nil {
		return nil, err
	}
	w.tuns, _ = w.system.tuns(settings.tunPrefixes)
	w.loaded = true
	if err = w.load(w.tuns); err != nil {
		return nil, fail(codeInternal, "load the kill switch rules: %w", err)
	}
	if err = pfAnchorsUsed(w.system); err != nil {
		return nil, err
	}
	if err = w.cutConnections(); err != nil {
		return nil, err
	}
	clearStale(w.system, w.id)
	log.Printf("guard: pf anchor %s armed, tun %v", w.anchor(), w.tuns)
	return nil, nil
}

// sign takes the lock and the reference to pf.
func (w *pfWall) sign() (err error) {
	if w.id, err = w.system.newID(); err != nil {
		return fail(codeInternal, "generate the anchor id: %w", err)
	}
	lock, err := w.system.makeLock(w.id)
	if err != nil {
		return fail(codeInternal, "create the kill switch lock: %w", err)
	}
	w.lock = lock
	if err = lock.take(); err != nil {
		return fail(codeInternal, "lock %s: %w", lock.name(), err)
	}
	if w.reference, err = w.system.enable(); err != nil {
		return fail(codeInternal, "enable pf: %w", err)
	}
	if err = lock.write(writeReference(w.reference)); err != nil {
		return fail(codeInternal, "record the pf token: %w", err)
	}
	return nil
}

// cutConnections: pf does not ask the rules about connections that it already knows. They may only stay if another guard
// has been blocking all along. FenOsa's own connections end here too, since its rule wants to see their beginning.
func (w *pfWall) cutConnections() error {
	if w.settings.keepStates && otherGuardBlocks(w.system, w.id) {
		return nil
	}
	if _, err := w.system.pfctl(nil, "-F", "states"); err != nil {
		return fail(codeInternal, "flush the pf states: %w", err)
	}
	return nil
}

func (w *pfWall) load(tuns []string) error {
	_, err := w.system.pfctl([]byte(pfRules(w.settings, tuns)), "-o", "none", "-a", w.anchor(), "-f", "-")
	return err
}

func (w *pfWall) lower() {
	if w.lock == nil {
		return
	}
	if w.loaded {
		w.clear()
	}
	if w.reference.Held() {
		if err := w.system.release(w.reference); err != nil {
			log.Printf("guard: release the pf reference: %v", err)
		}
		w.reference = pfctl.Reference{}
	}
	if err := w.lock.remove(); err != nil {
		log.Printf("guard: %v", err)
	}
	w.lock.close()
	w.lock = nil
}

// clear tries twice: rules that stay would keep the computer off the network.
func (w *pfWall) clear() {
	err := w.system.flush(w.anchor())
	if err != nil {
		err = w.system.flush(w.anchor())
	}
	if err != nil {
		log.Printf("guard: %v", err)
	}
	w.loaded = false
}

func (w *pfWall) duties() []duty {
	return []duty{{onChange: true, do: w.followTun}, {do: w.check}}
}

// followTun: the name of the Tun changes with each connection. If the change fails, the next round tries again, but the
// user hears of it only once.
func (w *pfWall) followTun() (string, error) {
	tuns, err := w.system.tuns(w.settings.tunPrefixes)
	if err != nil || slices.Equal(tuns, w.tuns) {
		return "", nil
	}
	if err = w.load(tuns); err != nil {
		log.Printf("guard: reload pf rules for tun %v: %v", tuns, err)
		if w.lost {
			return "", nil
		}
		w.lost = true
		return "the kill switch could not follow the tun interface: " + err.Error(), nil
	}
	w.tuns, w.lost = tuns, false
	log.Printf("guard: tun %v", tuns)
	return "", nil
}

// check lets it pass once when pfctl ends without a result.
func (w *pfWall) check() (string, error) {
	err := w.stillBlocking()
	if err == nil {
		w.unsure = false
		return "", nil
	}
	if errors.Is(err, pfctl.ErrIncomplete) && !w.unsure {
		w.unsure = true
		log.Printf("guard: pf check did not finish, retrying: %v", err)
		return "", nil
	}
	log.Printf("guard: pf check failed: %v", err)
	return "", fail(codeTampered, textPFGone)
}

func (w *pfWall) stillBlocking() error {
	info, err := w.system.pfctl(nil, "-s", "info")
	if err != nil {
		return err
	}
	if !strings.Contains(info, "Status: Enabled") {
		return errors.New("pf is disabled")
	}
	rules, err := w.system.pfctl(nil, "-a", w.anchor(), "-s", "rules")
	if err != nil {
		return err
	}
	if strings.TrimSpace(rules) == "" {
		return fmt.Errorf("pf anchor %s is empty", w.anchor())
	}
	return pfAnchorsUsed(w.system)
}

// pfAnchorsUsed: without this line of /etc/pf.conf pf would never look at our rules.
func pfAnchorsUsed(system pfSystem) error {
	rules, err := system.pfctl(nil, "-s", "rules")
	if err != nil {
		return fail(codeInternal, "read the pf main ruleset: %w", err)
	}
	for line := range strings.Lines(rules) {
		if strings.HasPrefix(strings.TrimSpace(line), `anchor "`+pfctl.RootAnchor+`/*"`) {
			return nil
		}
	}
	return fail(codeUnsupported, "the pf main ruleset (/etc/pf.conf) does not evaluate com.apple anchors")
}

// clearStale removes what guards left behind that died without their clean-up. own is the guard that asks, if any.
func clearStale(system pfSystem, own string) {
	if !system.root() {
		return
	}
	for _, id := range otherGuards(system, own) {
		clearGuard(system, id)
	}
}

func otherGuards(system pfSystem, own string) []string {
	anchors, err := system.pfctl(nil, "-a", pfctl.RootAnchor, "-s", "Anchors")
	if err != nil {
		return nil
	}
	var ids []string
	for line := range strings.Lines(anchors) {
		id, ours := strings.CutPrefix(strings.TrimSpace(line), pfPrefix)
		if ours && id != own && pfID.MatchString(id) {
			ids = append(ids, id)
		}
	}
	return ids
}

// otherGuardBlocks is asked after our own rules are in place. If another guard is alive with its rules now, there was no
// moment without any.
func otherGuardBlocks(system pfSystem, own string) bool {
	return slices.ContainsFunc(otherGuards(system, own), func(id string) bool {
		if !guardLives(system, id) {
			return false
		}
		rules, err := system.pfctl(nil, "-a", pfPrefix+id, "-s", "rules")
		return err == nil && strings.TrimSpace(rules) != ""
	})
}

func guardLives(system pfSystem, id string) bool {
	lock, err := system.openLock(id)
	if err != nil {
		return false
	}
	defer lock.close()
	return errors.Is(lock.take(), errLockHeld)
}

func clearGuard(system pfSystem, id string) {
	anchor := pfPrefix + id
	lock, err := system.openLock(id)
	if errors.Is(err, fs.ErrNotExist) {
		// A guard deletes its lock file last, so nobody looks after this anchor.
		if err = system.flush(anchor); err != nil {
			log.Printf("kill switch: %v", err)
			return
		}
		log.Printf("kill switch: removed the orphaned pf anchor %s", anchor)
		return
	}
	if err != nil {
		return
	}
	defer lock.close()
	// Without the lock the guard is alive. Without the file another process has just done the same clean-up.
	if lock.take() != nil || !lock.exists() {
		return
	}
	noted := lock.read()
	if err = system.flush(anchor); err != nil {
		log.Printf("kill switch: %v", err)
		return
	}
	if reference, ok := readReference(noted); ok {
		_ = system.release(reference)
	}
	_ = lock.remove()
	log.Printf("kill switch: removed the pf anchor %s of a dead guard", anchor)
}

func writeReference(reference pfctl.Reference) string {
	return reference.Token + " " + reference.PID + "\n"
}

func readReference(noted string) (pfctl.Reference, bool) {
	words := strings.Fields(noted)
	if len(words) != 2 {
		return pfctl.Reference{}, false
	}
	return pfctl.Reference{Token: words[0], PID: words[1]}, true
}
