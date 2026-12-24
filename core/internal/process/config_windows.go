// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"errors"
	"os"

	"golang.org/x/sys/windows"
)

// createConfig can use %TEMP%: the folder belongs to the user alone, and links need a right that others lack.
func createConfig() (*os.File, string, error) {
	file, err := os.CreateTemp("", configPattern)
	if err != nil {
		return nil, "", err
	}
	return file, file.Name(), nil
}

// letUserRead matters only when the program runs under another token than ours. Mostly that is the same user, who can
// read the file anyway, so a failure is no reason to give up.
func letUserRead(file *os.File) error {
	_ = grantRead(file)
	return nil
}

// grantRead adds read access for the local users to the rights the file already has.
func grantRead(file *os.File) error {
	users, err := windows.CreateWellKnownSid(windows.WinBuiltinUsersSid)
	if err != nil {
		return err
	}
	handle, err := reopen(file)
	if err != nil {
		return err
	}
	defer windows.CloseHandle(handle)
	security, err := windows.GetSecurityInfo(handle, windows.SE_FILE_OBJECT, windows.DACL_SECURITY_INFORMATION)
	if err != nil {
		return err
	}
	present, _, err := security.DACL()
	if err != nil {
		return err
	}
	extended, err := windows.ACLFromEntries([]windows.EXPLICIT_ACCESS{{
		AccessPermissions: windows.GENERIC_READ,
		AccessMode:        windows.GRANT_ACCESS,
		Inheritance:       windows.NO_INHERITANCE,
		Trustee: windows.TRUSTEE{
			TrusteeForm:  windows.TRUSTEE_IS_SID,
			TrusteeType:  windows.TRUSTEE_IS_GROUP,
			TrusteeValue: windows.TrusteeValueFromSID(users),
		},
	}}, present)
	if err != nil {
		return err
	}
	return windows.SetSecurityInfo(handle, windows.SE_FILE_OBJECT, windows.DACL_SECURITY_INFORMATION,
		nil, nil, extended, nil)
}

// reopen gets the right to change the access list, which Go's handle lacks. It has to go by the name, so it makes sure
// that it got the very same file and no link.
func reopen(file *os.File) (windows.Handle, error) {
	name, err := windows.UTF16PtrFromString(file.Name())
	if err != nil {
		return 0, err
	}
	const access = windows.WRITE_DAC | windows.READ_CONTROL
	const shareAll = windows.FILE_SHARE_READ | windows.FILE_SHARE_WRITE | windows.FILE_SHARE_DELETE
	const flags = windows.FILE_FLAG_OPEN_REPARSE_POINT | windows.FILE_FLAG_BACKUP_SEMANTICS
	handle, err := windows.CreateFile(name, access, shareAll, nil, windows.OPEN_EXISTING, flags, 0)
	if err != nil {
		return 0, err
	}
	if err = sameFile(windows.Handle(file.Fd()), handle); err != nil {
		windows.CloseHandle(handle)
		return 0, err
	}
	return handle, nil
}

func sameFile(original, reopened windows.Handle) error {
	var want, got windows.ByHandleFileInformation
	if err := windows.GetFileInformationByHandle(original, &want); err != nil {
		return err
	}
	if err := windows.GetFileInformationByHandle(reopened, &got); err != nil {
		return err
	}
	if got.VolumeSerialNumber != want.VolumeSerialNumber || got.FileIndexHigh != want.FileIndexHigh ||
		got.FileIndexLow != want.FileIndexLow || got.FileAttributes&windows.FILE_ATTRIBUTE_REPARSE_POINT != 0 {
		return errors.New("the config file was swapped")
	}
	return nil
}
