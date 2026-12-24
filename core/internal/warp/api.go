// FenOsa · 2026-12-23 · GPL-3.0

package warp

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/http/httptrace"
	"net/url"
	"slices"
	"strings"
	"sync/atomic"

	E "github.com/sagernet/sing/common/exceptions"
)

// The API answers only to what looks like Cloudflare's own Android client.
const (
	apiVersion    = "v0a4471"
	clientVersion = "a-6.35-4471"
	userAgent     = "WARP for Android"

	maxAnswer = 1 << 20
)

// The second host still answers in networks that stall connections to the first.
var knownHosts = []string{"api.cloudflareclient.com", "api.devices.cloudflare.com"}

// HostCount is the number of hosts that Register may have to try one after another; callers size their time limit by it.
func HostCount(apiHosts []string) int {
	return len(hostList(apiHosts))
}

// hostList cleans up what the user typed: whole links are accepted, repeated hosts are dropped.
func hostList(typed []string) []string {
	var hosts []string
	for _, host := range typed {
		host = strings.ToLower(strings.TrimSpace(host))
		host = strings.TrimPrefix(host, "https://")
		host = strings.TrimPrefix(host, "http://")
		if end := strings.IndexAny(host, "/?#"); end >= 0 {
			host = host[:end]
		}
		if host != "" && !slices.Contains(hosts, host) {
			hosts = append(hosts, host)
		}
	}
	if len(hosts) == 0 {
		return slices.Clone(knownHosts)
	}
	return hosts
}

type api struct {
	http *http.Client
}

func (a *api) close() {
	a.http.CloseIdleConnections()
}

// register makes a new device on the first host that takes it and returns that host with the answer.
func (a *api) register(ctx context.Context, hosts []string, request newDevice) (string, *device, error) {
	var failures []string
	for _, host := range hosts {
		registered, connected, err := a.registerAt(ctx, host, request)
		if err == nil {
			return host, registered, nil
		}
		failures = append(failures, host+": "+reason(err).Error())
		// A server that got the request may have made the device even though its answer was lost. The next host would
		// then make a second one, unless this one said no.
		if (connected && !refused(err)) || ctx.Err() != nil {
			break
		}
	}
	return "", nil, E.New(strings.Join(failures, "; "))
}

func (a *api) registerAt(ctx context.Context, host string, request newDevice) (registered *device, connected bool, err error) {
	var got atomic.Bool
	ctx = httptrace.WithClientTrace(ctx, &httptrace.ClientTrace{
		GotConn: func(httptrace.GotConnInfo) { got.Store(true) },
	})
	registered, err = a.send(ctx, http.MethodPost, host, "/reg", "", request)
	return registered, got.Load(), err
}

// changeKey gives a registered device another key and tunnel type.
func (a *api) changeKey(ctx context.Context, host string, registered *device, key newKey) (*device, error) {
	return a.send(ctx, http.MethodPatch, host, "/reg/"+registered.ID, registered.Token, key)
}

func (a *api) send(ctx context.Context, method, host, path, token string, message any) (*device, error) {
	content, err := json.Marshal(message)
	if err != nil {
		return nil, err
	}
	request, err := http.NewRequestWithContext(ctx, method, "https://"+host+"/"+apiVersion+path, bytes.NewReader(content))
	if err != nil {
		return nil, err
	}
	request.Header.Set("User-Agent", userAgent)
	request.Header.Set("CF-Client-Version", clientVersion)
	request.Header.Set("Content-Type", "application/json; charset=UTF-8")
	if token != "" {
		request.Header.Set("Authorization", "Bearer "+token)
	}
	response, err := a.http.Do(request)
	if err != nil {
		return nil, err
	}
	defer response.Body.Close()
	return readAnswer(response)
}

func readAnswer(response *http.Response) (*device, error) {
	content, err := io.ReadAll(io.LimitReader(response.Body, maxAnswer))
	if err != nil {
		return nil, E.Cause(err, "read response")
	}
	if response.StatusCode/100 != 2 {
		return nil, &httpError{code: response.StatusCode, text: failureText(response, content)}
	}
	answer := new(device)
	if err = json.Unmarshal(content, answer); err != nil {
		return nil, E.Cause(err, "decode response")
	}
	return answer, nil
}

type httpError struct {
	code int
	text string
}

func (e *httpError) Error() string { return e.text }

func failureText(response *http.Response, content []byte) string {
	if response.StatusCode == http.StatusTooManyRequests {
		return "rate limited by Cloudflare, try again later"
	}
	var answer failure
	if json.Unmarshal(content, &answer) != nil {
		return response.Status
	}
	var messages []string
	for _, item := range answer.Errors {
		if item.Message != "" {
			messages = append(messages, item.Message)
		}
	}
	if len(messages) == 0 {
		return response.Status
	}
	return response.Status + ": " + strings.Join(messages, "; ")
}

// refused reports whether the API itself turned the request down, so that surely no device was made.
func refused(err error) bool {
	var answered *httpError
	return errors.As(err, &answered) && answered.code/100 == 4 && answered.code != http.StatusTooManyRequests
}

// reason drops the method and the URL that net/http puts in front of its errors.
func reason(err error) error {
	var wrapped *url.Error
	if errors.As(err, &wrapped) {
		return wrapped.Err
	}
	return err
}
