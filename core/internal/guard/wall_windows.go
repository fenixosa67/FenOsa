// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"cmp"
	"fmt"
	"log"
	"os"
	"slices"
	"strconv"
	"strings"
	"sync"
	"unsafe"

	"FenOsaCore/internal/usertoken"
	"FenOsaCore/internal/winipcfg"

	"golang.org/x/sys/windows"
)

const textGone = "the kill switch firewall rules were removed (the Base Filtering Engine restarted or another program deleted them)"

// filterWall blocks with filters of the Windows Filtering Platform.
type filterWall struct {
	tunName string

	// lock is for everything below: the duties run at the same time.
	lock       sync.Mutex
	engine     *engine
	blocks     []uint64
	tuns       []tunAdapter
	tunPermits []uint64
}

func newWall() (wall, error) {
	if !usertoken.Elevated() {
		return nil, fail(codePrivilege, "the kill switch needs the core to run with administrator rights")
	}
	return &filterWall{}, nil
}

func (w *filterWall) raise(settings *settings) ([]string, error) {
	self, err := os.Executable()
	if err != nil {
		return nil, fmt.Errorf("locate the FenOsaCore executable: %w", err)
	}
	programs, warnings, err := identify(allowedPrograms(self, settings.programs, permitted))
	defer forget(programs)
	if err != nil {
		return nil, err
	}
	w.tunName = settings.tunName
	tuns, err := findTuns(w.tunName)
	if err != nil {
		return nil, err
	}

	w.lock.Lock()
	defer w.lock.Unlock()
	if w.engine, err = openEngine(); err != nil {
		return nil, err
	}
	if err = w.engine.atomically(func() error { return w.install(settings, programs, tuns) }); err != nil {
		return nil, fmt.Errorf("install the kill switch rules: %w", err)
	}
	w.logTuns()
	return warnings, nil
}

func (w *filterWall) install(settings *settings, programs []*fwpByteBlob, tuns []tunAdapter) (err error) {
	if err = w.engine.addSublayer(); err != nil {
		return err
	}
	if _, err = w.engine.add(lastingRules(settings, programs)); err != nil {
		return err
	}
	if w.blocks, err = w.engine.add(blockRules()); err != nil {
		return err
	}
	w.tuns = tuns
	w.tunPermits, err = w.engine.add(tunRules(tuns))
	return err
}

func (w *filterWall) lower() {
	w.lock.Lock()
	defer w.lock.Unlock()
	if w.engine != nil {
		w.engine.close()
		w.engine = nil
	}
}

func (w *filterWall) duties() []duty {
	duties := []duty{{do: w.check}}
	if w.tunName != "" {
		duties = append(duties, duty{onChange: true, do: w.followTun})
	}
	return duties
}

func (w *filterWall) check() (string, error) {
	w.lock.Lock()
	defer w.lock.Unlock()
	if err := w.engine.holds(w.blocks); err != nil {
		log.Printf("guard: %v", err)
		return "", fail(codeTampered, textGone)
	}
	return "", nil
}

// followTun: the Tun comes and goes with the connection, and each time it is another adapter. If the change fails, the
// old permits stay, and the next round tries again.
func (w *filterWall) followTun() (string, error) {
	tuns, err := findTuns(w.tunName)
	if err != nil {
		log.Printf("guard: %v", err)
		return "", nil
	}
	w.lock.Lock()
	defer w.lock.Unlock()
	if slices.Equal(tuns, w.tuns) {
		return "", nil
	}
	var permits []uint64
	err = w.engine.atomically(func() (err error) {
		if permits, err = w.engine.add(tunRules(tuns)); err != nil {
			return err
		}
		return w.engine.remove(w.tunPermits)
	})
	if err != nil {
		log.Printf("guard: update the tun permits: %v", err)
		return "", nil
	}
	w.tuns, w.tunPermits = tuns, permits
	w.logTuns()
	return "", nil
}

func (w *filterWall) logTuns() {
	if w.tunName != "" && len(w.tuns) == 0 {
		log.Printf("guard: tun %s is absent", w.tunName)
	}
	for _, tun := range w.tuns {
		log.Printf("guard: tun %s is LUID %#x, index %d", w.tunName, tun.luid, tun.index)
	}
}

// allowedPrograms begins with the core itself, the one that must not be missing.
func allowedPrograms(self string, more ...[]string) []string {
	programs := []string{self}
	for _, path := range slices.Concat(more...) {
		if !containsPath(programs, path) {
			programs = append(programs, path)
		}
	}
	return programs
}

// identify asks Windows how its filters call the programs. One that cannot be found is left out, except for the first.
func identify(paths []string) (programs []*fwpByteBlob, warnings []string, err error) {
	var missing []string
	for i, path := range paths {
		program, err := programID(path)
		switch {
		case err == nil:
			programs = append(programs, program)
		case i == 0:
			return nil, nil, fmt.Errorf("resolve the app ID of %s: %w", path, err)
		default:
			missing = append(missing, fmt.Sprintf("%s (%v)", path, err))
		}
	}
	if len(missing) > 0 {
		warnings = []string{"the kill switch cannot exempt " + strings.Join(missing, "; ")}
	}
	return programs, warnings, nil
}

func programID(path string) (*fwpByteBlob, error) {
	name, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return nil, err
	}
	var id *fwpByteBlob
	err = fwpmGetAppIdFromFileName0(name, &id)
	return id, err
}

func forget(programs []*fwpByteBlob) {
	for i := range programs {
		fwpmFreeMemory0(unsafe.Pointer(&programs[i]))
	}
}

// findTuns goes by the name alone. An address would not do: the local network may use the same ones.
func findTuns(name string) ([]tunAdapter, error) {
	if name == "" {
		return nil, nil
	}
	rows, err := winipcfg.GetIfTable2Ex(winipcfg.MibIfEntryNormal)
	if err != nil {
		return nil, fmt.Errorf("list network interfaces: %w", err)
	}
	var tuns []tunAdapter
	for i := range rows {
		if isTun(rows[i].Alias(), name) {
			tuns = append(tuns, tunAdapter{uint64(rows[i].InterfaceLUID), rows[i].InterfaceIndex})
		}
	}
	slices.SortFunc(tuns, func(a, b tunAdapter) int { return cmp.Compare(a.luid, b.luid) })
	return tuns, nil
}

// isTun also accepts "<name> 2": Windows names an adapter so while an old one still has the plain name.
func isTun(alias, name string) bool {
	if len(alias) < len(name) || !strings.EqualFold(alias[:len(name)], name) {
		return false
	}
	rest := alias[len(name):]
	if rest == "" {
		return true
	}
	number, numbered := strings.CutPrefix(rest, " ")
	_, err := strconv.ParseUint(number, 10, 16)
	return numbered && err == nil
}
