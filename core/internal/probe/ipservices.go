// FenOsa · 2026-12-23 · GPL-3.0

package probe

import (
	"cmp"
	"encoding/json"
	"errors"
	"slices"
	"strings"
)

// ipService is a website that tells its visitors their address.
type ipService struct {
	id  string // as in the window's setting exit_lookup_provider
	url string
	// parse returns the address and the country code, or the reason that the service gives for not telling them.
	parse func(body []byte) (ip, country string, err error)
}

var ipServices = []ipService{
	{"ip2location", "https://api.ip2location.io/", ipFields{"ip", "country_code", ip2locationRefusal}.parse},
	{"ip-api", "http://ip-api.com/json/", ipFields{"query", "countryCode", ipAPIRefusal}.parse},
	{"ipwho", "https://ipwho.is/", ipFields{"ip", "country_code", ipwhoRefusal}.parse},
	{"ipinfo", "https://ipinfo.io/json", ipFields{"ip", "country", nil}.parse},
	{"ipapi-co", "https://ipapi.co/json/", ipFields{"ip", "country_code", ipapiCoRefusal}.parse},
	{"freeipapi", "https://free.freeipapi.com/api/v1/json", ipFields{"ipAddress", "countryCode", nil}.parse},
	{"cloudflare", "https://www.cloudflare.com/cdn-cgi/trace", func(body []byte) (string, string, error) {
		return traceValue(body, "ip"), traceValue(body, "loc"), nil
	}},
}

// automaticIPServices is the order in which the window's own lookup asks them.
var automaticIPServices = []string{"ip2location", "ip-api", "ipwho", "ipinfo", "cloudflare"}

func ipServicesFor(id string) []ipService {
	if service, ok := ipServiceByID(strings.TrimSpace(id)); ok {
		return []ipService{service}
	}
	var services []ipService
	for _, id := range automaticIPServices {
		service, _ := ipServiceByID(id)
		services = append(services, service)
	}
	return services
}

func ipServiceByID(id string) (ipService, bool) {
	i := slices.IndexFunc(ipServices, func(service ipService) bool { return service.id == id })
	if i < 0 {
		return ipService{}, false
	}
	return ipServices[i], true
}

// ipFields reads a JSON object. refusal tells whether the service reports a failure, and why; the reason may be empty.
type ipFields struct {
	ip, country string
	refusal     func(answer jsonObject) (reason string, refused bool)
}

func (f ipFields) parse(body []byte) (string, string, error) {
	var answer jsonObject
	if err := json.Unmarshal(body, &answer); err != nil || answer == nil {
		return "", "", errors.New("unparsable answer")
	}
	if f.refusal != nil {
		if reason, refused := f.refusal(answer); refused {
			return "", "", errors.New(cmp.Or(reason, "the service reported a failure"))
		}
	}
	return answer.text(f.ip), answer.text(f.country), nil
}

type jsonObject map[string]any

// text returns nothing for "-" as well: that is how IP2Location says that it does not know.
func (o jsonObject) text(name string) string {
	text, _ := o[name].(string)
	if text = strings.TrimSpace(text); text == "-" {
		return ""
	}
	return text
}

func ip2locationRefusal(answer jsonObject) (string, bool) {
	failure, refused := answer["error"].(map[string]any)
	return jsonObject(failure).text("error_message"), refused
}

func ipAPIRefusal(answer jsonObject) (string, bool) {
	return answer.text("message"), answer.text("status") != "success"
}

func ipwhoRefusal(answer jsonObject) (string, bool) {
	success, given := answer["success"].(bool)
	return answer.text("message"), given && !success
}

func ipapiCoRefusal(answer jsonObject) (string, bool) {
	return answer.text("reason"), answer["error"] == true
}

// traceValue finds a value in the lines "name=value" of Cloudflare's trace.
func traceValue(body []byte, name string) string {
	var found string
	for line := range strings.Lines(string(body)) {
		if key, value, ok := strings.Cut(line, "="); ok && strings.TrimSpace(key) == name {
			found = strings.TrimSpace(value)
		}
	}
	return found
}
