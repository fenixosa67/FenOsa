// FenOsa · 2026-12-23 · GPL-3.0

package main

import (
	"os"
	"testing"
	"testing/synctest"
	"time"
)

func TestWaitForTooMuch(t *testing.T) {
	const fine, much = memoryTooMuch - 1, memoryTooMuch
	tests := []struct {
		name        string
		readings    []uint64 // one for each look at the heap; the last one ends the watch
		collections int
		after       time.Duration
	}{
		{"at once", []uint64{much, much}, 1, memoryInterval},
		{"after a quiet while", []uint64{0, fine, fine, much, much + 5}, 1, 4 * memoryInterval},
		{"a burst first", []uint64{much, fine, much, much}, 2, 2*memoryInterval + memoryPause},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			synctest.Test(t, func(t *testing.T) {
				looks, collections, begin := 0, 0, time.Now()
				used := waitForTooMuch(func() uint64 {
					looks++
					return test.readings[looks-1]
				}, func() { collections++ })
				if used != test.readings[len(test.readings)-1] || looks != len(test.readings) {
					t.Errorf("returned %d after %d looks", used, looks)
				}
				if collections != test.collections {
					t.Errorf("%d collections, want %d", collections, test.collections)
				}
				if took := time.Since(begin); took != test.after {
					t.Errorf("took %v, want %v", took, test.after)
				}
			})
		})
	}
}

func TestLiveHeapIsReadable(t *testing.T) {
	if used := liveHeap(); used >= memoryTooMuch {
		t.Errorf("a test process with %d bytes in use", used)
	}
}

func TestHeapProfile(t *testing.T) {
	folder := t.TempDir()
	for _, name := range []string{"TMP", "TEMP", "TMPDIR"} {
		t.Setenv(name, folder)
	}
	path, err := writeHeapProfile()
	if err != nil {
		t.Fatal(err)
	}
	if info, err := os.Stat(path); err != nil || info.Size() == 0 {
		t.Errorf("profile %s: %v", path, err)
	}
}
