// FenOsa · 2026-12-23 · GPL-3.0

package main

import (
	"fmt"
	"log"
	"os"
	"runtime"
	"runtime/debug"
	"runtime/metrics"
	"runtime/pprof"
	"time"

	"FenOsaCore/internal/memory"
)

const (
	// memoryTooMuch is below the usual limit. With so much really in use the garbage collector would run without a break to
	// stay under it.
	memoryTooMuch = 1536 << 20

	memoryInterval = 2 * time.Second
	// memoryPause comes after a forced collection, which stops everything: a busy core just below the threshold must not
	// go through one every two seconds.
	memoryPause = 30 * time.Second
)

// watchMemory ends a core that keeps too much, and leaves a profile behind that shows what it was.
func watchMemory() {
	live := waitForTooMuch(liveHeap, debug.FreeOSMemory)
	log.Printf("memory watchdog: %d MiB live after a forced GC, %d goroutines", live>>20, runtime.NumGoroutine())
	if path, err := writeHeapProfile(); err != nil {
		log.Printf("memory watchdog: could not write heap profile: %v", err)
	} else {
		log.Printf("memory watchdog: heap profile written to %s", path)
	}
	panic(fmt.Sprintf("Live heap reached %d MiB after a forced GC, this is not normal", live>>20))
}

// waitForTooMuch returns when too much is in use even right after a collection. The number from the last ordinary one can
// be old, and in a burst of work it counts what was needed for a moment only.
func waitForTooMuch(live func() uint64, collect func()) uint64 {
	for {
		time.Sleep(memoryInterval)
		if live() < memoryTooMuch {
			continue
		}
		collect()
		if used := live(); used >= memoryTooMuch {
			return used
		}
		time.Sleep(memoryPause)
	}
}

// liveHeap is what the last collection found in use. The size of the heap would be the wrong number: it includes the
// garbage, and grows up to the limit in a healthy core too. Without a limit nothing is too much.
func liveHeap() uint64 {
	if memory.Unlimited() {
		return 0
	}
	sample := []metrics.Sample{{Name: "/gc/heap/live:bytes"}}
	metrics.Read(sample)
	return sample[0].Value.Uint64()
}

func writeHeapProfile() (string, error) {
	// The random name matters: the core can be root, and a link waiting under a name that is easy to guess would make it
	// overwrite any file.
	file, err := os.CreateTemp("", "fenosa-core-heap-*.pprof")
	if err != nil {
		return "", err
	}
	defer file.Close()
	if err = pprof.WriteHeapProfile(file); err != nil {
		return "", err
	}
	return file.Name(), file.Sync()
}
