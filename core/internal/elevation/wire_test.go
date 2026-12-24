// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"encoding/base64"
	"errors"
	"io"
	"maps"
	"strings"
	"testing"
	"time"
)

func TestParseRequest(t *testing.T) {
	valid := request{Version: 1, Mode: ModeGuard, Window: 7, Job: 9, Stdout: 3, Folder: `C:\a "b"`,
		Env: map[string]string{"FENOSA_GUARD": "1"}}
	line, err := valid.line()
	if err != nil {
		t.Fatal(err)
	}
	const want = `{"v":1,"mode":"guard","gui_pid":7,"stdin":0,"stdout":3,"stderr":0,"job":9,"cwd":"C:\\a \"b\"",` +
		`"env":{"FENOSA_GUARD":"1"}}`
	if line != want {
		t.Errorf("got  %s\nwant %s", line, want)
	}
	got, err := parseRequest(line)
	if err != nil || got.Window != 7 || got.Folder != valid.Folder || !maps.Equal(got.Env, valid.Env) {
		t.Errorf("got %+v, %v", got, err)
	}
	tests := []struct{ line, err string }{
		{`{"v":2,"mode":"core","gui_pid":7,"job":9}`, `unsupported request (version 2, mode "core")`},
		{`{"v":1,"mode":"shell","gui_pid":7,"job":9}`, `unsupported request (version 1, mode "shell")`},
		{`{"v":1,"mode":"core","gui_pid":0,"job":9}`, `unsupported request (version 1, mode "core")`},
		{`{"v":1,"mode":"core","gui_pid":-1,"job":9}`, `unsupported request (version 1, mode "core")`},
		{`{"v":1,"mode":"core","gui_pid":7}`, `unsupported request (version 1, mode "core")`},
		{`{`, "invalid request: unexpected end of JSON input"},
	}
	for _, test := range tests {
		if _, err := parseRequest(test.line); err == nil || err.Error() != test.err {
			t.Errorf("%s: got %v, want %s", test.line, err, test.err)
		}
	}
}

func TestParseGrant(t *testing.T) {
	encode := func(text string) string { return base64.RawURLEncoding.EncodeToString([]byte(text)) }
	tests := []struct {
		argument string
		want     grant
		fails    bool
	}{
		{encode(`{"core":"C:\\ä\\core.exe","gui":"D:\\w.exe"}`), grant{`C:\ä\core.exe`, `D:\w.exe`}, false},
		{encode(`{"core":"a"}`), grant{}, true},
		{encode(`{"gui":"a"}`), grant{}, true},
		{encode(`x`), grant{}, true},
		{"*", grant{}, true},
		{"", grant{}, true},
	}
	for _, test := range tests {
		got, err := parseGrant(test.argument)
		if (err != nil) != test.fails || !test.fails && got != test.want {
			t.Errorf("%q: got %+v, %v", test.argument, got, err)
		}
	}
}

func TestParseAddress(t *testing.T) {
	good := address{stub: 4294967295, request: 1, reply: 18446744073709551615}
	if got, err := parseAddress(good.String()); err != nil || got != good {
		t.Errorf("got %+v, %v", got, err)
	}
	for _, bad := range []string{"", "1:2", "1:2:3:4", "4294967296:1:1", "a:1:1", "1:-1:1", "1:1:", " 1:1:1"} {
		if _, err := parseAddress(bad); err == nil {
			t.Errorf("%q was accepted", bad)
		}
	}
}

func TestAnswers(t *testing.T) {
	if pid, process, err := parseReady(readyLine(12, 340)); err != nil || pid != 12 || process != 340 {
		t.Errorf("got %d, %d, %v", pid, process, err)
	}
	for _, bad := range []string{"", "OK", "OK 1", "OK 1 2 3", "NO 1 2", "OK x 2", "OK 1 x", "OK 4294967296 2"} {
		_, _, err := parseReady(bad)
		if want := "unexpected answer from the elevated core: \"" + bad + "\""; err == nil || err.Error() != want {
			t.Errorf("got %v, want %s", err, want)
		}
	}
	if pipe, err := parseChannel(channelLine(77)); err != nil || pipe != 77 {
		t.Errorf("got %d, %v", pipe, err)
	}
	for _, bad := range []string{"", "77", "PIPE", "PIPE ", "PIPE x", "PIPE 7 7"} {
		if _, err := parseChannel(bad); err == nil {
			t.Errorf("%q was accepted", bad)
		}
	}
	if got := failedLine(errors.New("a\r\nb")); got != "ERR a  b" {
		t.Errorf("got %q", got)
	}
}

func TestPassing(t *testing.T) {
	got := passing([]string{"FENOSA_CORE_SOCKET=s=t", "fenosa_guard=1", "PATH=x", "FENOSA_ELEVATION_TASK=t", "XRAY_A=1",
		"xray_b=2", "ENABLE_DEPRECATED_X=", "GODEBUG=1", "GOTRACEBACK=crash", "=C:=C:\\", "XRAY_", "TEMP=t"})
	want := map[string]string{"FENOSA_CORE_SOCKET": "s=t", "fenosa_guard": "1", "XRAY_A": "1", "xray_b": "2",
		"ENABLE_DEPRECATED_X": "", "GOTRACEBACK": "crash"}
	if !maps.Equal(got, want) {
		t.Errorf("got %q, want %q", got, want)
	}
}

func TestLines(t *testing.T) {
	source := newLines(strings.NewReader("one\r\ntwo\n\nlast"))
	for _, want := range []string{"one", "two", "", "last"} {
		if got, err := source.next(time.Second); err != nil || got != want {
			t.Errorf("got %q, %v, want %q", got, err, want)
		}
	}
	if _, err := source.next(0); err != io.EOF {
		t.Errorf("got %v at the end", err)
	}
	if _, err := newLines(strings.NewReader(strings.Repeat("x", maxLine+1))).next(0); err == nil || err == io.EOF {
		t.Errorf("got %v for an endless line", err)
	}
	silent, _ := io.Pipe()
	_, err := newLines(silent).next(10 * time.Millisecond)
	if _, late := errors.AsType[lateError](err); !late {
		t.Errorf("got %v from a silent source", err)
	}
}
