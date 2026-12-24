// FenOsa · 2026-12-23 · GPL-3.0

package ipc

import (
	"errors"
	"log"
	"os"
	"strings"
	"testing"
)

func quiet(t *testing.T) *strings.Builder {
	var text strings.Builder
	log.SetOutput(&text)
	t.Cleanup(func() { log.SetOutput(os.Stderr) })
	return &text
}

func TestPersist(t *testing.T) {
	refused := errors.New("refused")
	tests := []struct {
		name  string
		dial  func(attempt int) error
		dials int
		want  string
	}{
		{"at once", func(int) error { return nil }, 1, ""},
		{"the window is late", func(attempt int) error {
			if attempt < 4 {
				return refused
			}
			return nil
		}, 4, ""},
		{"nobody there", func(int) error { return refused }, 10, "failed to connect to GUI socket after 10 attempts: refused"},
		{"a stranger", func(int) error { return stranger("peer %d", 7) }, 1, "ipc: peer 7"},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			logged := quiet(t)
			dials := 0
			_, err := persist(0, func() (int, error) {
				dials++
				return dials, test.dial(dials)
			})
			got := ""
			if err != nil {
				got = err.Error()
			}
			if got != test.want || dials != test.dials {
				t.Errorf("got %q after %d dials, want %q after %d", got, dials, test.want, test.dials)
			}
			if test.dials == 4 && !strings.Contains(logged.String(), "IPC connect attempt 3/10 failed: refused\n") {
				t.Errorf("log: %q", logged.String())
			}
		})
	}
}
