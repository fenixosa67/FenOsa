// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"testing"
	"unsafe"

	"golang.org/x/sys/windows"
)

// The restricted token can be made by anybody from their own token, so the tests see the real one.
func TestRestrictedTokenHasNoPowerLeft(t *testing.T) {
	own, err := Own(windows.TOKEN_QUERY | windows.TOKEN_DUPLICATE)
	if err != nil {
		t.Fatal(err)
	}
	defer own.Close()
	token, err := restricted(own)
	if err != nil {
		t.Fatal(err)
	}
	defer token.Close()
	if token.IsElevated() {
		t.Error("it is elevated")
	}
	groups, err := token.GetTokenGroups()
	if err != nil {
		t.Fatal(err)
	}
	for _, group := range groups.AllGroups() {
		denyOnly := group.Attributes&windows.SE_GROUP_USE_FOR_DENY_ONLY != 0
		if isAdministrators(group.Sid) && !denyOnly {
			t.Errorf("%s still counts", group.Sid)
		}
	}
	if level := integrity(t, token); level > 0x2000 {
		t.Errorf("integrity 0x%x is above medium", level)
	}
	if count := privileges(t, token); count > 1 { // SeChangeNotifyPrivilege always stays
		t.Errorf("%d privileges are left", count)
	}
}

func TestUserOfThisProcess(t *testing.T) {
	sid, err := User(windows.CurrentProcess())
	if err != nil {
		t.Fatal(err)
	}
	own, err := Own(windows.TOKEN_QUERY)
	if err != nil {
		t.Fatal(err)
	}
	defer own.Close()
	want, err := own.GetTokenUser()
	if err != nil {
		t.Fatal(err)
	}
	if !windows.EqualSid(sid, want.User.Sid) {
		t.Errorf("got %s, want %s", sid, want.User.Sid)
	}
}

func integrity(t *testing.T, token windows.Token) uint32 {
	t.Helper()
	buffer := information(t, token, windows.TokenIntegrityLevel)
	sid := (*windows.Tokenmandatorylabel)(unsafe.Pointer(&buffer[0])).Label.Sid
	return sid.SubAuthority(uint32(sid.SubAuthorityCount()) - 1)
}

func privileges(t *testing.T, token windows.Token) uint32 {
	t.Helper()
	buffer := information(t, token, windows.TokenPrivileges)
	return (*windows.Tokenprivileges)(unsafe.Pointer(&buffer[0])).PrivilegeCount
}

func information(t *testing.T, token windows.Token, class uint32) []byte {
	t.Helper()
	buffer := make([]byte, 4096)
	var size uint32
	if err := windows.GetTokenInformation(token, class, &buffer[0], uint32(len(buffer)), &size); err != nil {
		t.Fatal(err)
	}
	return buffer[:size]
}
