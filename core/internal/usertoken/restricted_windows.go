// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"errors"
	"fmt"
	"runtime"
	"unsafe"

	"golang.org/x/sys/windows"
)

// restricted does to our own token what UAC does at logon: no privileges, the administrator groups count only where they
// deny something, medium integrity. User and session stay ours, so a child keeps its profile and temporary folder.
func restricted(own windows.Token) (windows.Token, error) {
	source, err := primary(own)
	if err != nil {
		return 0, err
	}
	defer source.Close()
	stripped, err := strip(source)
	if err != nil {
		return 0, err
	}
	// The duplicate stays stripped and has the access rights that lowering the integrity needs.
	token, err := primary(stripped)
	stripped.Close()
	if err != nil {
		return 0, err
	}
	if err = lowerIntegrity(token); err != nil {
		token.Close()
		return 0, fmt.Errorf("cannot lower integrity level: %w", err)
	}
	if token.IsElevated() {
		token.Close()
		return 0, errors.New("restricted token is still elevated")
	}
	return token, nil
}

// Flags of CreateRestrictedToken.
const (
	disableMaxPrivilege = 0x1
	luaToken            = 0x4 // marks the token as filtered by UAC; some systems refuse the flag
)

var createRestrictedToken = windows.NewLazySystemDLL("advapi32.dll").NewProc("CreateRestrictedToken")

func strip(token windows.Token) (windows.Token, error) {
	groups, err := token.GetTokenGroups()
	if err != nil {
		return 0, err
	}
	// The identifiers point into groups, which has to outlive the calls.
	defer runtime.KeepAlive(groups)
	var denyOnly []windows.SIDAndAttributes
	for _, group := range groups.AllGroups() {
		if isAdministrators(group.Sid) {
			denyOnly = append(denyOnly, windows.SIDAndAttributes{Sid: group.Sid})
		}
	}
	stripped, err := callCreateRestrictedToken(token, disableMaxPrivilege|luaToken, denyOnly)
	if err != nil {
		stripped, err = callCreateRestrictedToken(token, disableMaxPrivilege, denyOnly)
	}
	return stripped, err
}

func callCreateRestrictedToken(token windows.Token, flags uintptr, denyOnly []windows.SIDAndAttributes) (windows.Token, error) {
	var stripped windows.Token
	ok, _, err := createRestrictedToken.Call(uintptr(token), flags,
		uintptr(len(denyOnly)), uintptr(unsafe.Pointer(unsafe.SliceData(denyOnly))),
		0, 0, 0, 0,
		uintptr(unsafe.Pointer(&stripped)))
	if ok == 0 {
		return 0, err
	}
	return stripped, nil
}

// isAdministrators knows the local group and, by the end of their identifiers, the powerful groups of a domain.
func isAdministrators(sid *windows.SID) bool {
	if sid == nil || !sid.IsValid() {
		return false
	}
	if sid.IsWellKnown(windows.WinBuiltinAdministratorsSid) {
		return true
	}
	parts := make([]uint32, sid.SubAuthorityCount())
	for i := range parts {
		parts[i] = sid.SubAuthority(uint32(i))
	}
	return isDomainAdministrators(parts)
}

func lowerIntegrity(token windows.Token) error {
	medium, err := windows.CreateWellKnownSid(windows.WinMediumLabelSid)
	if err != nil {
		return err
	}
	label := windows.Tokenmandatorylabel{
		Label: windows.SIDAndAttributes{Sid: medium, Attributes: windows.SE_GROUP_INTEGRITY},
	}
	return windows.SetTokenInformation(token, windows.TokenIntegrityLevel, (*byte)(unsafe.Pointer(&label)), label.Size())
}
