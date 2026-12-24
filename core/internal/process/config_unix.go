// FenOsa · 2026-12-23 · GPL-3.0

//go:build unix

package process

import "os"

// createConfig avoids $TMPDIR as root, because the user chose it. A folder of root's in the sticky /tmp can be neither
// swapped nor listed by others, but the user can open the file in it.
func createConfig() (*os.File, string, error) {
	if os.Geteuid() != 0 {
		file, err := os.CreateTemp("", configPattern)
		if err != nil {
			return nil, "", err
		}
		return file, file.Name(), nil
	}
	folder, err := os.MkdirTemp("/tmp", "fenosa-extra-")
	if err != nil {
		return nil, "", err
	}
	if err = letOthersPass(folder); err != nil {
		discard(folder)
		return nil, "", err
	}
	file, err := os.CreateTemp(folder, "extra-*.conf")
	if err != nil {
		discard(folder)
		return nil, "", err
	}
	return file, folder, nil
}

func letOthersPass(folder string) error {
	opened, err := os.Open(folder)
	if err != nil {
		return err
	}
	defer opened.Close()
	return opened.Chmod(0o711)
}

func letUserRead(file *os.File) error {
	if os.Geteuid() == 0 {
		uid := os.Getuid()
		if uid == 0 {
			// There is no user to give it to, and launch will refuse anyway.
			return nil
		}
		if err := file.Chown(uid, os.Getgid()); err != nil {
			return err
		}
	}
	return file.Chmod(0o600)
}
