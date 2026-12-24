// FenOsa · 2026-12-23 · GPL-3.0

// Package usertoken deals with the access token of the elevated core: whether it is elevated, and how to get back to the
// ordinary rights of the user for everything that does not need more.
package usertoken

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

// Own opens the core's token. The pseudo-handle of GetCurrentProcessToken would be simpler, but Windows 7 refuses every
// question asked through it.
func Own(access uint32) (windows.Token, error) {
	var token windows.Token
	err := windows.OpenProcessToken(windows.CurrentProcess(), access, &token)
	return token, err
}

// Elevated tells whether the core runs with administrator rights.
func Elevated() bool {
	token, err := Own(windows.TOKEN_QUERY)
	if err != nil {
		return false
	}
	defer token.Close()
	return token.IsElevated()
}

// User is the account a process runs under.
func User(process windows.Handle) (*windows.SID, error) {
	var token windows.Token
	if err := windows.OpenProcessToken(process, windows.TOKEN_QUERY, &token); err != nil {
		return nil, err
	}
	defer token.Close()
	user, err := token.GetTokenUser()
	if err != nil {
		return nil, err
	}
	return user.User.Sid.Copy()
}

// primary duplicates a token into one that can start a process and still be adjusted.
func primary(token windows.Token) (windows.Token, error) {
	const access = windows.TOKEN_ASSIGN_PRIMARY | windows.TOKEN_DUPLICATE | windows.TOKEN_QUERY |
		windows.TOKEN_ADJUST_DEFAULT | windows.TOKEN_ADJUST_SESSIONID
	return duplicate(token, access, windows.TokenPrimary)
}

func duplicate(token windows.Token, access uint32, kind uint32) (windows.Token, error) {
	var copied windows.Token
	if err := windows.DuplicateTokenEx(token, access, nil, windows.SecurityImpersonation, kind, &copied); err != nil {
		return 0, err
	}
	return copied, nil
}

// OwnNewObjects makes the user the owner of everything the core creates from now on. For an elevated token that would be
// the administrators, and the user could not manage the files in their own folders.
func OwnNewObjects() error {
	token, err := Own(windows.TOKEN_ADJUST_DEFAULT | windows.TOKEN_QUERY)
	if err != nil {
		return err
	}
	defer token.Close()
	user, err := token.GetTokenUser()
	if err != nil {
		return err
	}
	owner := struct{ sid *windows.SID }{user.User.Sid} // TOKEN_OWNER
	return windows.SetTokenInformation(token, windows.TokenOwner,
		(*byte)(unsafe.Pointer(&owner)), uint32(unsafe.Sizeof(owner)))
}
