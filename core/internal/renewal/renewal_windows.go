// FenOsa · 2026-12-25 · GPL-3.0

package renewal

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"

	"golang.org/x/sys/windows"
)

const (
	coreName    = "FenoCore.exe"
	libraryName = "libcronet.dll"
	listName    = "FenoCore.signed"
	recordName  = "grant.json"
)

// Adopt belongs to systems where the core's own file carries the rights.
func Adopt([]string) error {
	return errors.New("no permission for the core is registered, or it did not work")
}

// Replace puts the core of the new version, which lies in the folder of the program, in the place of this elevated copy.
// The scheduled task stays as it is. installed is the core that the consent was given for.
func Replace(installed string) error {
	r, err := readRelease(filepath.Join(filepath.Dir(installed), listName))
	if err != nil {
		return err
	}
	self, err := os.Executable()
	if err != nil {
		return err
	}
	return replaceAll(filepath.Dir(installed), filepath.Dir(self), r)
}

// part is a file of the core, and how the record calls its size and its time. Feno compares them with those of the
// original to notice an update, see CoreGrant.cpp.
type part struct {
	name, size, changed string
}

var parts = []part{{coreName, "size", "mtime"}, {libraryName, "cronet_size", "cronet_mtime"}}

func replaceAll(from, to string, r *release) error {
	record, err := readRecord(to)
	if err != nil {
		return err
	}
	removeLeftovers(to)
	var ready []string
	for _, p := range parts {
		delete(record, p.size)
		delete(record, p.changed)
		sum, listed := r.sums[p.name]
		if !listed {
			if p.name == coreName {
				return errors.New("the release has no core")
			}
			continue
		}
		about, content, err := load(filepath.Join(from, p.name), sum)
		if err != nil {
			return fmt.Errorf("%s: %w", p.name, err)
		}
		if p.name == coreName {
			if err = hideConsole(content); err != nil {
				return err
			}
		}
		if err = os.WriteFile(filepath.Join(to, p.name+".tmp"), content, 0o644); err != nil {
			return err
		}
		record[p.size], record[p.changed] = about.Size(), about.ModTime().UnixMilli()
		ready = append(ready, p.name)
	}
	// Only now, with everything complete and checked, the old files go.
	for _, name := range ready {
		if err = moveIn(to, name); err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
	}
	record["version"] = r.version
	return writeRecord(to, record)
}

func load(path string, sum [32]byte) (os.FileInfo, []byte, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, nil, err
	}
	defer file.Close()
	about, err := file.Stat()
	if err != nil {
		return nil, nil, err
	}
	var content bytes.Buffer
	err = copyVerified(&content, file, sum)
	return about, content.Bytes(), err
}

// hideConsole makes a program with windows out of the console program, which is one number in the file. Otherwise the
// task scheduler would open a console window for it.
func hideConsole(program []byte) error {
	const (
		headerPointer = 0x3C
		optionalAt    = 24 // behind the signature and the file header
		subsystemAt   = 68
		windowed      = 2
		console       = 3
	)
	bad := errors.New("the core is not a console program")
	if len(program) < headerPointer+4 || !bytes.HasPrefix(program, []byte("MZ")) {
		return bad
	}
	header := int64(binary.LittleEndian.Uint32(program[headerPointer:]))
	subsystem := header + optionalAt + subsystemAt
	if subsystem+2 > int64(len(program)) || !bytes.HasPrefix(program[header:], []byte("PE\x00\x00")) {
		return bad
	}
	if binary.LittleEndian.Uint16(program[subsystem:]) != console {
		return bad
	}
	binary.LittleEndian.PutUint16(program[subsystem:], windowed)
	return nil
}

// moveIn replaces a file by the complete new one next to it. This very program is one of them: Windows lets nobody
// replace a program that is running, but it does let it be renamed.
func moveIn(folder, name string) error {
	path := filepath.Join(folder, name)
	fresh := path + ".tmp"
	if os.Rename(fresh, path) == nil {
		return nil
	}
	aside, err := moveAside(path)
	if err != nil {
		return err
	}
	if err = os.Rename(fresh, path); err != nil {
		return errors.Join(err, os.Rename(aside, path))
	}
	return nil
}

func moveAside(path string) (string, error) {
	stem := path[:len(path)-len(filepath.Ext(path))]
	for n := 1; n < 1000; n++ {
		aside := fmt.Sprintf("%s.%d.old", stem, n)
		if _, err := os.Lstat(aside); err == nil {
			continue
		}
		if err := os.Rename(path, aside); err != nil {
			return "", err
		}
		if name, err := windows.UTF16PtrFromString(aside); err == nil {
			_ = windows.MoveFileEx(name, nil, windows.MOVEFILE_DELAY_UNTIL_REBOOT)
		}
		return aside, nil
	}
	return "", errors.New("too many old files")
}

func removeLeftovers(folder string) {
	for _, pattern := range []string{"*.old", "*.tmp"} {
		found, _ := filepath.Glob(filepath.Join(folder, pattern))
		for _, path := range found {
			_ = os.Remove(path)
		}
	}
}

func readRecord(folder string) (map[string]any, error) {
	file, err := os.Open(filepath.Join(folder, recordName))
	if err != nil {
		return nil, err
	}
	defer file.Close()
	record := make(map[string]any)
	if err = json.NewDecoder(io.LimitReader(file, 64<<10)).Decode(&record); err != nil {
		return nil, fmt.Errorf("read the record: %w", err)
	}
	return record, nil
}

func writeRecord(folder string, record map[string]any) error {
	text, err := json.Marshal(record)
	if err != nil {
		return err
	}
	return os.WriteFile(filepath.Join(folder, recordName), text, 0o644)
}
