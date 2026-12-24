// FenOsa · 2026-12-23 · GPL-3.0

package winproc

import (
	"strings"

	"golang.org/x/sys/windows"
)

// Volumes turns the kernel's names of disks into drive letters.
type Volumes []volume

type volume struct {
	device string // \Device\HarddiskVolume3
	drive  string // C:
}

// ReadVolumes asks which device stands behind each letter. Network paths have one device for all of them.
func ReadVolumes() Volumes {
	volumes := Volumes{{device: `\Device\Mup`, drive: `\`}}
	target := make([]uint16, windows.MAX_PATH)
	for letter := 'A'; letter <= 'Z'; letter++ {
		drive := string(letter) + ":"
		name, err := windows.UTF16PtrFromString(drive)
		if err != nil {
			continue
		}
		size, err := windows.QueryDosDevice(name, &target[0], uint32(len(target)))
		if err != nil || size == 0 {
			continue
		}
		// The answer may list older targets of the letter after the current one.
		if device := windows.UTF16ToString(target[:size]); device != "" {
			volumes = append(volumes, volume{device: device, drive: drive})
		}
	}
	return volumes
}

// DrivePath translates \Device\HarddiskVolume3\x into C:\x; it is empty when no letter fits.
func (v Volumes) DrivePath(devicePath string) string {
	for _, volume := range v {
		// The whole name has to match: HarddiskVolume1 is also the beginning of HarddiskVolume10.
		length := len(volume.device)
		if len(devicePath) > length && devicePath[length] == '\\' && strings.EqualFold(devicePath[:length], volume.device) {
			return volume.drive + devicePath[length:]
		}
	}
	return ""
}

// ResolvedImage is the real location of an opened process's program, fit for comparing it with ResolvedPath.
func ResolvedImage(process windows.Handle) (string, error) {
	name, err := ImageName(process)
	if err != nil {
		return "", err
	}
	if strings.HasPrefix(name, `\Device\`) {
		if path := ReadVolumes().DrivePath(name); path != "" {
			name = path
		}
	}
	return ResolvedPath(name), nil
}

// ResolvedPath follows links and junctions to the real file. It asks Windows instead of filepath.EvalSymlinks, which
// gives up on NTFS junctions (Scoop's "current" folder is one). A path that cannot be opened comes back unchanged.
func ResolvedPath(path string) string {
	name, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return path
	}
	const shareAll = windows.FILE_SHARE_READ | windows.FILE_SHARE_WRITE | windows.FILE_SHARE_DELETE
	// No access rights are asked for: a bare handle is enough to learn the name. The flag allows folders.
	file, err := windows.CreateFile(name, 0, shareAll, nil, windows.OPEN_EXISTING, windows.FILE_FLAG_BACKUP_SEMANTICS, 0)
	if err != nil {
		return path
	}
	defer windows.CloseHandle(file)
	if final := finalPath(file); final != "" {
		return withoutLongPrefix(final)
	}
	return path
}

func finalPath(file windows.Handle) string {
	buffer := make([]uint16, windows.MAX_PATH)
	for range 2 {
		size, err := windows.GetFinalPathNameByHandle(file, &buffer[0], uint32(len(buffer)), 0)
		if err != nil || size == 0 {
			return ""
		}
		if int(size) <= len(buffer) {
			return windows.UTF16ToString(buffer[:size])
		}
		// Too small: the answer is the size that is needed, with the closing zero.
		buffer = make([]uint16, size)
	}
	return ""
}

// withoutLongPrefix drops the \\?\ that Windows puts in front of every final path.
func withoutLongPrefix(path string) string {
	if share, found := strings.CutPrefix(path, `\\?\UNC\`); found {
		return `\\` + share
	}
	return strings.TrimPrefix(path, `\\?\`)
}
