// FenOsa · 2026-12-23 · GPL-3.0

//go:build debug

package boxmain

import (
	"encoding/json"
	"net/http"
	_ "net/http/pprof"
	"runtime"
	"runtime/debug"

	"github.com/dustin/go-humanize"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing/common/json/badjson"
)

const debugAddress = "0.0.0.0:8964"

// A debug build serves its profiles, for developers.
func init() {
	http.HandleFunc("/debug/gc", func(answer http.ResponseWriter, _ *http.Request) {
		answer.WriteHeader(http.StatusNoContent)
		go debug.FreeOSMemory()
	})
	http.HandleFunc("/debug/memory", func(answer http.ResponseWriter, _ *http.Request) {
		encoder := json.NewEncoder(answer)
		encoder.SetIndent("", "  ")
		_ = encoder.Encode(memoryUse())
	})
	go func() {
		if err := http.ListenAndServe(debugAddress, nil); err != nil {
			log.Debug(err)
		}
	}()
}

func memoryUse() *badjson.JSONObject {
	var stats runtime.MemStats
	runtime.ReadMemStats(&stats)
	use := &badjson.JSONObject{}
	use.Put("heap", humanize.IBytes(stats.HeapInuse))
	use.Put("stack", humanize.IBytes(stats.StackInuse))
	use.Put("idle", humanize.IBytes(stats.HeapIdle-stats.HeapReleased))
	use.Put("goroutines", runtime.NumGoroutine())
	use.Put("rss", peakMegabytes())
	return use
}
