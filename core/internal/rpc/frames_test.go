// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"bytes"
	"encoding/hex"
	"io"
	"net"
	"strings"
	"testing"
	"time"
)

// The window reads and writes these bytes with its own code, so they are written out here.
func TestFrames(t *testing.T) {
	const asked = "07000000" + "0400" + "53746f70" + "02000000" + "0a00" // number 7, "Stop", two bytes
	content, err := hex.DecodeString(asked + asked[:12])
	if err != nil {
		t.Fatal(err)
	}
	questions := newQuestions(bytes.NewReader(content))
	got, err := questions.next()
	if err != nil || got.number != 7 || got.method != "Stop" || !bytes.Equal(got.data, []byte{10, 0}) {
		t.Errorf("read %+v, %v", got, err)
	}
	if _, err = questions.next(); err == nil {
		t.Error("half a question was accepted")
	}

	tests := []struct {
		answer reply
		want   string
	}{
		{reply{data: []byte{1, 2, 3}}, "05000000" + "00" + "03000000" + "010203"},
		{reply{}, "05000000" + "00" + "00000000"},
		{refusef("no %s", "x"), "05000000" + "01" + "04000000" + "6e6f2078"},
	}
	for _, test := range tests {
		if got := hex.EncodeToString(test.answer.frame(5)); got != test.want {
			t.Errorf("%+v became %s, want %s", test.answer, got, test.want)
		}
	}
}

func TestAnswer(t *testing.T) {
	table := methodTable{
		"Echo":   func(data []byte) ([]byte, error) { return data, nil },
		"Broken": func([]byte) ([]byte, error) { panic("oh no") },
	}
	tests := []struct {
		method  string
		refused bool
		data    string
	}{
		{"Echo", false, "abc"},
		{"Broken", true, "core panic in Broken: oh no"},
		{"Nothing", true, "unknown method: Nothing"},
		{"", true, "unknown method: "},
	}
	for _, test := range tests {
		got := table.answer(question{method: test.method, data: []byte("abc")})
		if got.refused != test.refused || string(got.data) != test.data {
			t.Errorf("%s: %v %q", test.method, got.refused, got.data)
		}
	}
}

// ask sends one question over the channel and reads the reply to it.
func ask(t *testing.T, window net.Conn, number byte, method string, data []byte) (refused bool, answer []byte) {
	t.Helper()
	frame := append([]byte{number, 0, 0, 0, byte(len(method)), 0}, method...)
	frame = append(append(frame, byte(len(data)), 0, 0, 0), data...)
	if _, err := window.Write(frame); err != nil {
		t.Fatal(err)
	}
	var head [9]byte
	if _, err := io.ReadFull(window, head[:]); err != nil {
		t.Fatal(err)
	}
	if head[0] != number {
		t.Fatalf("reply to question %d, want %d", head[0], number)
	}
	answer = make([]byte, int(head[5])|int(head[6])<<8|int(head[7])<<16)
	if _, err := io.ReadFull(window, answer); err != nil {
		t.Fatal(err)
	}
	return head[4] != 0, answer
}

func TestServeOverAChannel(t *testing.T) {
	window, conn := net.Pipe()
	ended := make(chan struct{})
	go func() {
		defer close(ended)
		newCore(false).serve(conn)
	}()
	if refused, answer := ask(t, window, 1, "Stop", nil); refused || len(answer) != 0 {
		t.Errorf("Stop: %v %q", refused, answer)
	}
	if refused, answer := ask(t, window, 2, "Sotp", nil); !refused || string(answer) != "unknown method: Sotp" {
		t.Errorf("a wrong name: %v %q", refused, answer)
	}
	if refused, answer := ask(t, window, 3, "Start", []byte{0xff}); !refused || !strings.Contains(string(answer), "proto") {
		t.Errorf("a broken message: %v %q", refused, answer)
	}
	_ = window.Close()
	select {
	case <-ended:
	case <-time.After(5 * time.Second):
		t.Error("still serving a window that is gone")
	}
}
