// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"os"
)

// configPattern is the name of the file where the user's temporary folder can be trusted.
const configPattern = "fenosa-extra-*.conf"

// WriteConfig saves the extra core's configuration where only FenOsa's user can read it. The second result is what has
// to go into Command.Scratch: the file itself or the folder made for it.
func WriteConfig(content string) (path string, scratch string, err error) {
	file, scratch, err := createConfig()
	if err != nil {
		return "", "", err
	}
	if err = fill(file, content); err != nil {
		discard(scratch)
		return "", "", err
	}
	return file.Name(), scratch, nil
}

// fill closes the file. Its access rights are changed through the open file and not through its name, which somebody
// could point elsewhere in the meantime.
func fill(file *os.File, content string) error {
	_, err := file.WriteString(content)
	if err == nil {
		err = letUserRead(file)
	}
	if closeErr := file.Close(); err == nil {
		err = closeErr
	}
	return err
}
