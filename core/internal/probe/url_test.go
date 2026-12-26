// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"net/http"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func TestURLTest(t *testing.T) {
	var requests atomic.Int32
	world := newWorld(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		n := requests.Add(1)
		switch r.URL.Path {
		case "/slow-start":
			if n == 1 {
				time.Sleep(100 * time.Millisecond)
			}
		case "/once":
			if n > 1 {
				time.Sleep(time.Second)
			}
		case "/headers":
			w.(http.Flusher).Flush()
			select {
			case <-r.Context().Done():
			case <-time.After(time.Second):
			}
		case "/dead":
			time.Sleep(time.Second)
		case "/moved":
			http.Redirect(w, r, "/dead", http.StatusFound)
		}
	}), noNames)
	box := newTestBox(&outbound{tag: "exit", dial: world.dial})
	tests := []struct {
		path      string
		twice     bool
		error     string
		requests  int32
		notLonger time.Duration
	}{
		{path: "/", requests: 1},
		{path: "/slow-start", twice: true, requests: 2, notLonger: 90 * time.Millisecond},
		{path: "/once", twice: true, requests: 2},
		{path: "/dead", twice: true, error: "context deadline exceeded", requests: 1},
		{path: "/moved", requests: 1},
		{path: "/headers", requests: 1},
	}
	for _, test := range tests {
		requests.Store(0)
		results := BatchURLTest(t.Context(), box, []string{"exit"}, "http://a.fenosa-test.com"+test.path, 1, test.twice, 300*time.Millisecond)
		if len(results) != 1 {
			t.Fatalf("%s: %d results", test.path, len(results))
		}
		result := results[0]
		if text := errorText(result.Error); test.error == "" && text != "" || !strings.HasSuffix(text, test.error) {
			t.Errorf("%s: %s", test.path, text)
		}
		if requests.Load() != test.requests || result.Finished.Before(result.Started) {
			t.Errorf("%s: %d requests", test.path, requests.Load())
		}
		if test.path == "/headers" && result.Finished.Sub(result.Started) > 200*time.Millisecond {
			t.Errorf("connection check waited for the body: %v", result.Finished.Sub(result.Started))
		}
		if test.notLonger > 0 && result.Duration > test.notLonger {
			t.Errorf("%s: %v", test.path, result.Duration)
		}
	}
	if left := BatchURLTest(t.Context(), box, []string{"exit"}, "http://a.fenosa-test.com/", 1, false, 0); left[0].Error != nil || len(URLReporter.Results()) != 0 {
		t.Error(left[0].Error, "or results left behind")
	}
}
