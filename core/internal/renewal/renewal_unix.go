// FenOsa · 2026-12-25 · GPL-3.0

//go:build unix

package renewal

import (
	"crypto/sha256"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"syscall"
)

const coreName = "FenoCore"

// Adopt gives the unpacked core of a new version the rights of this one: root owns it, and it runs as root whoever
// starts it. It runs before the update puts the new files in place, while this core still has its rights. The arguments
// are the new core and the list of its release.
func Adopt(arguments []string) error {
	if len(arguments) != 2 {
		return errors.New("expected the new core and its list")
	}
	if os.Geteuid() != 0 {
		return errors.New("this core has no administrator rights itself")
	}
	r, err := readRelease(arguments[1])
	if err != nil {
		return err
	}
	return adopt(arguments[0], r, 0, 0)
}

// Replace belongs to the elevated copy, which exists only on Windows.
func Replace(string) error { return errors.New("there is no elevated copy here") }

func adopt(core string, r *release, uid, gid int) error {
	folder, name := filepath.Split(core)
	want, listed := r.sums[name]
	if name != coreName || !listed {
		return fmt.Errorf("the release has no %q", name)
	}
	// Everything below happens inside this folder, even if somebody puts another one or a link in its place.
	root, err := os.OpenRoot(folder)
	if err != nil {
		return err
	}
	defer root.Close()
	if err = belongsToUser(root); err != nil {
		return err
	}
	fresh := name + ".new"
	if err = root.Remove(fresh); err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	// The user must not be able to write into the file that gets the rights, not even through a file opened earlier. So
	// it is a new one, and nobody else has it open.
	target, err := root.OpenFile(fresh, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
	if err != nil {
		return err
	}
	if err = fill(target, root, name, want, uid, gid); err == nil {
		err = root.Rename(fresh, name)
	}
	if err != nil {
		_ = root.Remove(fresh)
	}
	return err
}

func fill(target *os.File, root *os.Root, name string, want [sha256.Size]byte, uid, gid int) error {
	defer target.Close()
	about, err := root.Lstat(name)
	if err != nil {
		return err
	}
	if !about.Mode().IsRegular() {
		return fmt.Errorf("%s is not a file", name)
	}
	source, err := root.Open(name)
	if err != nil {
		return err
	}
	defer source.Close()
	if err = copyVerified(target, source, want); err != nil {
		return err
	}
	// The order matters: a change of the owner takes the second right away.
	if err = target.Chown(uid, gid); err != nil {
		return err
	}
	if err = target.Chmod(0o755 | os.ModeSetuid); err != nil {
		return err
	}
	return target.Sync()
}

// belongsToUser keeps the core with its rights out of folders that the user could not write to without them.
func belongsToUser(root *os.Root) error {
	about, err := root.Stat(".")
	if err != nil {
		return err
	}
	if owner, known := about.Sys().(*syscall.Stat_t); !known || int(owner.Uid) != os.Getuid() {
		return errors.New("the folder belongs to somebody else")
	}
	return nil
}
