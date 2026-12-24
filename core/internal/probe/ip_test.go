// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"io"
	"net/http"
	"strconv"
	"strings"
	"testing"
	"time"
)

func TestReadIPAnswers(t *testing.T) {
	tests := []struct {
		id     string
		status int
		body   string
		want   string // "address country" or the error
	}{
		{"ip2location", 200, `{"ip":"192.0.2.1","country_code":"de"}`, "192.0.2.1 DE"},
		{"ip2location", 200, `{"ip":"192.0.2.1","country_code":"-"}`, "192.0.2.1 "},
		{"ip2location", 429, `{"error":{"error_code":1,"error_message":"too many"}}`, "HTTP 429: too many"},
		{"ip-api", 200, `{"status":"success","query":"::ffff:192.0.2.1","countryCode":"NL"}`, "192.0.2.1 NL"},
		{"ip-api", 200, `{"status":"fail","message":"private range"}`, "private range"},
		{"ipwho", 200, `{"success":false}`, "the service reported a failure"},
		{"ipwho", 200, `{"ip":" 2001:DB8::1 ","country_code":"US"}`, "2001:db8::1 US"},
		{"ipinfo", 200, `{"ip":"192.0.2.1","country":"FR"}`, "192.0.2.1 FR"},
		{"ipapi-co", 200, `{"error":true,"reason":"RateLimited"}`, "RateLimited"},
		{"freeipapi", 200, `{"ipAddress":"192.0.2.1","countryCode":"JP"}`, "192.0.2.1 JP"},
		{"freeipapi", 503, `{}`, "HTTP 503"},
		{"freeipapi", 200, `{}`, "no IP in the answer"},
		{"freeipapi", 200, `null`, "unparsable answer"},
		{"freeipapi", 403, `<html>`, "HTTP 403: unparsable answer"},
		{"cloudflare", 200, "fl=1\nip=2001:db8::2\nloc=SE\n", "2001:db8::2 SE"},
	}
	for _, test := range tests {
		service, ok := ipServiceByID(test.id)
		if !ok {
			t.Fatal(test.id)
		}
		info, err := service.read(test.status, []byte(test.body))
		got := info.IP + " " + info.CountryCode
		if err != nil {
			got = err.Error()
		}
		if got != test.want {
			t.Errorf("%s %s: %q", test.id, test.body, got)
		}
	}
}

func TestIPServicesInTurn(t *testing.T) {
	world := newWorld(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/dead":
			time.Sleep(300 * time.Millisecond)
		case "/good":
			_, _ = io.WriteString(w, `{"ip":"192.0.2.9","country":"DE"}`)
		default:
			status, _ := strconv.Atoi(r.URL.Path[1:])
			w.WriteHeader(status)
		}
	}), noNames)
	box := newTestBox(&outbound{tag: "exit", dial: world.dial})
	exit, err := newExit(box, "exit")
	if err != nil {
		t.Fatal(err)
	}
	for paths, want := range map[string]string{
		"good":     "192.0.2.9",
		"500,good": "192.0.2.9",
		"500":      "HTTP 500: unparsable answer",
		"200,404":  "404: HTTP 404: unparsable answer",
		"dead":     `Get "http://a.fenosa-test.com/dead": context deadline exceeded`,
		// The way out is broken: the second service is not asked.
		"dead,good": `dead: Get "http://a.fenosa-test.com/dead": context deadline exceeded`,
	} {
		var services []ipService
		for path := range strings.SplitSeq(paths, ",") {
			services = append(services, ipService{path, "http://a.fenosa-test.com/" + path, ipFields{"ip", "country", nil}.parse})
		}
		info, err := lookUpExit(t.Context(), exit, services, false, 200*time.Millisecond)
		if got := info.IP + errorText(err); got != want {
			t.Errorf("%s: %s", paths, got)
		}
	}
}

func TestChoiceOfIPServices(t *testing.T) {
	for id, want := range map[string]string{
		"":            "ip2location ip-api ipwho ipinfo cloudflare",
		"auto":        "ip2location ip-api ipwho ipinfo cloudflare",
		"ipapi-co":    "ipapi-co",
		" freeipapi ": "freeipapi",
	} {
		var got []string
		for _, service := range ipServicesFor(id) {
			got = append(got, service.id)
		}
		if strings.Join(got, " ") != want {
			t.Errorf("%q: %v", id, got)
		}
	}
}
