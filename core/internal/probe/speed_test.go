// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"context"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

// speedPages is a speed test site with one server, which is also a site with a file of 300 kB.
func speedPages(started chan<- struct{}) http.Handler {
	pages := http.NewServeMux()
	pages.HandleFunc("/api/js/servers", func(w http.ResponseWriter, _ *http.Request) {
		_, _ = io.WriteString(w, `[{"url":"http://speed.fenosa-test.com/upload.php","name":"Town","country":"Land","id":"1","host":"speed.fenosa-test.com:80","distance":3}]`)
	})
	pages.HandleFunc("/denied", func(w http.ResponseWriter, _ *http.Request) {
		http.Error(w, strings.Repeat("x", 100_000), http.StatusForbidden)
	})
	pages.HandleFunc("/file", func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write(make([]byte, 300_000)) })
	pages.HandleFunc("/endless", func(w http.ResponseWriter, r *http.Request) {
		_, _ = w.Write(make([]byte, 100_000))
		w.(http.Flusher).Flush()
		if started != nil {
			started <- struct{}{}
		}
		<-r.Context().Done()
	})
	pages.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.Copy(io.Discard, r.Body)
		_, _ = w.Write(make([]byte, 100_000))
	})
	return pages
}

func TestSimpleDownload(t *testing.T) {
	world := newWorld(t, speedPages(nil), noNames)
	box := newTestBox(&outbound{tag: "exit", dial: world.dial})
	run := func(path string, tags ...string) []*SpeedTestResult {
		return BatchSpeedTest(t.Context(), box, tags, false, false, true, "http://a.fenosa-test.com"+path, 200*time.Millisecond)
	}
	results := run("/file", "exit", "gone")
	if len(results) != 2 {
		t.Fatal(len(results))
	}
	file := results[0]
	if file.Error != nil || file.DlBytes != 300_000 || !strings.HasSuffix(file.DlSpeed, "bps") || file.UlSpeed != "" || file.ServerName != "N/A" {
		t.Errorf("%+v", file)
	}
	if text := errorText(results[1].Error); text != "no outbound with tag gone found" {
		t.Error(text)
	}
	if shown, running := SpTQuerier.Result(); running || shown != *file {
		t.Errorf("%v %+v", running, shown)
	}
	if denied := run("/denied", "exit")[0]; denied.Error == nil || denied.DlBytes != 0 || denied.DlSpeed != "" {
		t.Errorf("error page counted as a download: %+v", denied)
	}
	// The time limit ends a download, but does not make it a failure.
	if endless := run("/endless", "exit")[0]; endless.Error != nil || endless.Cancelled || endless.DlBytes != 100_000 {
		t.Errorf("%+v", endless)
	}
}

func TestCancelledDownload(t *testing.T) {
	started := make(chan struct{}, 1)
	world := newWorld(t, speedPages(started), noNames)
	box := newTestBox(&outbound{tag: "exit", dial: world.dial})
	ctx, cancel := context.WithCancel(t.Context())
	go func() {
		<-started
		time.Sleep(2 * sampleInterval)
		cancel()
	}()
	results := BatchSpeedTest(ctx, box, []string{"exit", "exit"}, false, false, true, "http://a.fenosa-test.com/endless", 5*time.Second)
	if len(results) != 1 || !results[0].Cancelled || results[0].Error != nil || results[0].DlBytes != 100_000 {
		t.Errorf("%d results, %+v", len(results), results[0])
	}
}

func TestSpeedServer(t *testing.T) {
	world := newWorld(t, speedPages(nil), noNames)
	box := newTestBox(&outbound{tag: "exit", dial: world.dial})
	both := BatchSpeedTest(t.Context(), box, []string{"exit"}, true, true, false, "", 300*time.Millisecond)[0]
	if both.Error != nil || both.DlBytes == 0 || both.UlBytes == 0 || both.DlSpeed == "" || both.UlSpeed == "" {
		t.Errorf("%+v", both)
	}
	up := BatchSpeedTest(t.Context(), box, []string{"exit"}, false, true, false, "", 300*time.Millisecond)[0]
	if up.Error != nil || up.DlBytes != 0 || up.UlBytes == 0 || up.DlSpeed != "" {
		t.Errorf("%+v", up)
	}
}

func TestSpeedText(t *testing.T) {
	for bytes, text := range map[float64]string{-1: "N/A", 0: "0.00Kbps", 125: "1.00Kbps", 124_999: "999.99Kbps", 125_000: "1.00Mbps", 125e6: "1.00Gbps", 5e9: "40.00Gbps"} {
		if got := speedText(bytes); got != text {
			t.Errorf("%v: %s", bytes, got)
		}
	}
	if perSecond(100, 0) != 0 || perSecond(100, 2*time.Second) != 50 {
		t.Error("wrong division")
	}
}

func TestVerifiedUploadRejected(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.Copy(io.Discard, r.Body)
		w.WriteHeader(http.StatusForbidden)
	}))
	defer server.Close()
	var sent meter
	if err := verifiedUpload(t.Context(), server.Client(), server.URL, time.Second, &sent); err == nil || sent.bytes.Load() != 0 {
		t.Fatal("rejected uploads must not count")
	}
}
