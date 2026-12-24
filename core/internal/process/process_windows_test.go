// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"os"
	"slices"
	"strings"
	"testing"

	"golang.org/x/sys/windows"
)

func TestEnvironmentBlock(t *testing.T) {
	tests := []struct {
		environment []string
		want        []uint16
	}{
		{nil, []uint16{0, 0}},
		{[]string{""}, []uint16{0, 0}},
		{[]string{"A=b", "", "C="}, []uint16{'A', '=', 'b', 0, 'C', '=', 0, 0}},
	}
	for _, test := range tests {
		got, err := environmentBlock(test.environment)
		if err != nil || !slices.Equal(got, test.want) {
			t.Errorf("environmentBlock(%q) = %v, %v", test.environment, got, err)
		}
	}
	if _, err := environmentBlock([]string{"A=\x00"}); err == nil {
		t.Error("a zero inside an entry was accepted")
	}
}

func TestUsersMayReadTheConfig(t *testing.T) {
	file, err := os.CreateTemp(t.TempDir(), configPattern)
	if err != nil {
		t.Fatal(err)
	}
	defer file.Close()
	if err = grantRead(file); err != nil {
		t.Fatal(err)
	}
	security, err := windows.GetNamedSecurityInfo(file.Name(), windows.SE_FILE_OBJECT, windows.DACL_SECURITY_INFORMATION)
	if err != nil {
		t.Fatal(err)
	}
	text := security.String()
	if strings.Contains(text, "NO_ACCESS_CONTROL") {
		t.Skip("the file system of the temporary folder keeps no access rights (FAT, exFAT)")
	}
	if !slices.Contains(accessEntries(text), "A;;FR;;;BU") {
		t.Errorf("no entry for the users: %s", text)
	}
}

// accessEntries cuts "D:(…)(…)" into its entries.
func accessEntries(text string) []string {
	var entries []string
	start := 0
	for i, r := range text {
		switch r {
		case '(':
			start = i + 1
		case ')':
			entries = append(entries, text[start:i])
		}
	}
	return entries
}

func TestSwappedConfigIsNoticed(t *testing.T) {
	folder := t.TempDir()
	first, err := os.CreateTemp(folder, "a")
	if err != nil {
		t.Fatal(err)
	}
	defer first.Close()
	second, err := os.CreateTemp(folder, "b")
	if err != nil {
		t.Fatal(err)
	}
	defer second.Close()
	if err = sameFile(windows.Handle(first.Fd()), windows.Handle(first.Fd())); err != nil {
		t.Error(err)
	}
	if err = sameFile(windows.Handle(first.Fd()), windows.Handle(second.Fd())); err == nil {
		t.Error("another file passed as the same one")
	}
}
