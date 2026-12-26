// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"bytes"
	"context"
	"crypto/sha256"
	"crypto/tls"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/sagernet/sing-box/common/certificate"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/common/metadata"
)

// answer is what a subscription address said, with everything that the provider put into the headers.
type answer struct {
	*document
	Title    string `json:"title,omitempty"`
	Up       int64  `json:"up"`
	Down     int64  `json:"down"`
	Total    int64  `json:"total"`
	Expires  int64  `json:"expires"`  // seconds since 1970
	Interval int    `json:"interval"` // hours
	Site     string `json:"site,omitempty"`
	Support  string `json:"support,omitempty"`
	Announce string `json:"announce,omitempty"`
	Error    string `json:"error,omitempty"`
}

const maxAnswer = 32 << 20

type dialFunc = func(ctx context.Context, network, address string) (net.Conn, error)

// throughServer leads through the running connection. Without one there is nothing.
func (e *Engine) throughServer() dialFunc {
	if !e.mu.TryLock() { // a start or a stop is under way
		return nil
	}
	now := e.running
	e.mu.Unlock()
	if now == nil {
		return nil
	}
	server, found := now.Outbound().Outbound(proxyTag)
	if !found {
		return nil
	}
	return func(ctx context.Context, network, address string) (net.Conn, error) {
		return server.DialContext(ctx, network, metadata.ParseSocksaddr(address))
	}
}

// anyWay asks directly and, when the network does not let it, once more through the running connection.
func anyWay[T any](e *Engine, ask func(dialFunc) (T, error)) (T, error) {
	answer, err := ask(nil)
	var network *url.Error
	if err == nil || !errors.As(err, &network) {
		return answer, err
	}
	dial := e.throughServer()
	if dial == nil {
		return answer, err
	}
	if other, second := ask(dial); second == nil || !errors.As(second, &network) {
		return other, second
	}
	return answer, err
}

// client does not depend on the certificates of the phone alone: those of old ones have expired.
func client(timeout time.Duration, mozilla bool, dial dialFunc) *http.Client {
	if dial == nil {
		dial = (&net.Dialer{Timeout: 15 * time.Second}).DialContext
	}
	config := &tls.Config{MinVersion: tls.VersionTLS12}
	if mozilla {
		store, err := certificate.NewStore(context.Background(), log.NewNOPFactory().Logger(), option.CertificateOptions{Store: "mozilla"})
		if err == nil {
			config.RootCAs = store.Pool()
		}
	}
	return &http.Client{Timeout: timeout, Transport: &http.Transport{
		DialContext: dial, TLSClientConfig: config, ForceAttemptHTTP2: true, TLSHandshakeTimeout: 15 * time.Second,
		DisableKeepAlives: true,
	}}
}

func isLoopback(host string) bool {
	ip := net.ParseIP(host)
	return host == "localhost" || ip != nil && ip.IsLoopback()
}

// FetchSubscription asks the provider. headers is a JSON object; what is in it goes only to the host of the address.
func (e *Engine) FetchSubscription(address string, headers string, mozilla bool) string {
	result, err := anyWay(e, func(dial dialFunc) (*answer, error) { return fetchWithPins(address, headers, mozilla, dial) })
	if err != nil {
		// The address is a secret, and errors of Go repeat it.
		var failed *url.Error
		if errors.As(err, &failed) {
			err = failed.Err
		}
		result = &answer{document: &document{}, Error: friendly(err)}
	}
	return string(mustJSON(result))
}

func friendly(err error) string {
	var dns *net.DNSError
	var timeout net.Error
	switch {
	case errors.As(err, &dns):
		return "Не удалось найти сервер провайдера. Проверьте ссылку и интернет."
	case errors.As(err, &timeout) && timeout.Timeout():
		return "Провайдер не ответил вовремя. Попробуйте ещё раз."
	}
	return err.Error()
}

var (
	errDeviceLimit = errors.New("Провайдер не пускает: достигнут предел устройств на этой подписке.")
	errNeedsDevice = errors.New("Провайдер требует ID устройства. Включите «Передавать ID устройства» для этой подписки.")
)

// badStatus is an answer that is no subscription and does not say why.
type badStatus int

func (s badStatus) Error() string {
	return fmt.Sprintf("Провайдер ответил ошибкой %d.", int(s))
}

func (s badStatus) mayBeAboutTheApp() bool {
	return s == 403 || s == 404 || s == 406 || s == 451 || s >= 500
}

var knownNames = []string{"INCY/2.1.0", nameWithConfigs}

// fetchWithPins asks a second time when the first answer leaves open how to tell a server from an impostor. Without a second answer the first
// one is good enough.
func fetchWithPins(address, headers string, mozilla bool, dial dialFunc) (*answer, error) {
	result, err := fetchByKnownName(address, headers, mozilla, dial)
	if err != nil || !lacksPins(result.Servers) {
		return result, err
	}
	extra := map[string]string{}
	_ = json.Unmarshal([]byte(headers), &extra)
	extra["User-Agent"] = nameWithConfigs
	if other, problem := fetchSubscription(address, string(mustJSON(extra)), mozilla, dial); problem == nil {
		completeByTwins(result.Servers, other.Servers)
	}
	return result, nil
}

// fetchByKnownName asks under the name of Feno. Some providers serve only the apps they know by name, and the others get an error that looks like
// a breakdown. Such a provider is asked again under names that providers know.
func fetchByKnownName(address, headers string, mozilla bool, dial dialFunc) (*answer, error) {
	result, err := fetchSubscription(address, headers, mozilla, dial)
	var status badStatus
	// Some providers answer an unknown app with HTTP 200 and a subscription made
	// only of placeholder links. Treat that the same way as an app-specific HTTP
	// error and retry with the formats used by known clients.
	appSpecific := errors.As(err, &status) && status.mayBeAboutTheApp()
	if err == nil && result != nil && len(result.Servers) == 0 && result.Problem != "" {
		appSpecific = true
	}
	if !appSpecific {
		return result, err
	}
	extra := map[string]string{}
	_ = json.Unmarshal([]byte(headers), &extra)
	hasDevice := extra["x-hwid"] != ""
	for _, name := range knownNames {
		extra["User-Agent"] = name
		other, problem := fetchSubscription(address, string(mustJSON(extra)), mozilla, dial)
		// A refusal with a reason tells the user more than the silent one.
		if (problem == nil && other != nil && len(other.Servers) > 0) || errors.Is(problem, errDeviceLimit) || errors.Is(problem, errNeedsDevice) {
			return other, problem
		}
	}
	if status >= 500 && !hasDevice {
		return nil, fmt.Errorf("%w Возможно, ему нужен ID устройства: включите его и повторите.", err)
	}
	return result, err
}

func fetchSubscription(address, headers string, mozilla bool, dial dialFunc) (*answer, error) {
	at, err := url.Parse(strings.TrimSpace(address))
	if err != nil || at.Host == "" || at.Scheme != "https" && at.Scheme != "http" {
		return nil, errors.New("Это не похоже на ссылку. Она должна начинаться с https://")
	}
	if at.Scheme == "http" && !isLoopback(at.Hostname()) {
		return nil, errors.New("Ссылка http:// не защищена: по дороге её может прочитать и подменить кто угодно. Попросите у провайдера https://")
	}
	request, err := http.NewRequest(http.MethodGet, at.String(), nil)
	if err != nil {
		return nil, err
	}
	extra := map[string]string{}
	_ = json.Unmarshal([]byte(headers), &extra)
	for name, value := range extra {
		if value != "" && !strings.ContainsAny(value, "\r\n") && len(value) < 1000 {
			request.Header.Set(name, value)
		}
	}
	web := client(40*time.Second, mozilla, dial)
	web.CheckRedirect = func(next *http.Request, via []*http.Request) error {
		if len(via) > 8 {
			return errors.New("слишком много переадресаций")
		}
		if next.URL.Scheme != "https" && !isLoopback(next.URL.Hostname()) {
			return errors.New("провайдер переадресовал на незащищённый адрес")
		}
		if next.URL.Host != at.Host {
			for name := range extra {
				if !strings.EqualFold(name, "User-Agent") {
					next.Header.Del(name)
				}
			}
		}
		return nil
	}
	response, err := web.Do(request)
	if err != nil {
		return nil, err
	}
	defer response.Body.Close()
	body, err := io.ReadAll(io.LimitReader(response.Body, maxAnswer))
	if err != nil {
		return nil, err
	}
	says := func(name string) bool { return strings.EqualFold(strings.TrimSpace(response.Header.Get(name)), "true") }
	switch {
	case says("x-hwid-max-devices-reached") || bytes.Contains(body, []byte("Device limit reached")):
		return nil, errDeviceLimit
	case says("x-hwid-not-supported") || bytes.Contains(body, []byte("HWID header required")):
		return nil, errNeedsDevice
	case response.StatusCode != http.StatusOK:
		return nil, badStatus(response.StatusCode)
	}
	start := bytes.ToLower(bytes.TrimSpace(body[:min(len(body), 200)]))
	if bytes.HasPrefix(start, []byte("<!doctype html")) || bytes.HasPrefix(start, []byte("<html")) {
		return nil, errors.New("По этой ссылке открывается страница сайта, а не подписка. Скопируйте ссылку на саму подписку.")
	}
	result := &answer{document: readDocument(body)}
	result.readNotes(func(name string) string {
		if value := response.Header.Get(name); value != "" {
			return value
		}
		return noteIn(body, name)
	})
	if len(result.Servers) == 0 {
		result.Error = "В подписке нет серверов."
		if result.Problem != "" {
			result.Error = "В подписке нет подходящих серверов: " + result.Problem
		}
	}
	return result, nil
}

// noteIn finds a line "#name: value" at the beginning of the answer. Some providers cannot set headers.
func noteIn(body []byte, name string) string {
	for _, line := range strings.SplitN(string(body[:min(len(body), 4096)]), "\n", 20) {
		key, value, found := strings.Cut(strings.TrimLeft(strings.TrimSpace(line), "#/; "), ":")
		if found && strings.EqualFold(strings.TrimSpace(key), name) {
			return strings.TrimSpace(value)
		}
	}
	return ""
}

func (a *answer) readNotes(note func(string) string) {
	a.Title, a.Announce = plain(note("profile-title")), plain(note("announce"))
	a.Site, a.Support = webAddress(note("profile-web-page-url")), webAddress(note("support-url"))
	a.Interval, _ = strconv.Atoi(strings.TrimSpace(note("profile-update-interval")))
	for _, part := range strings.Split(note("subscription-userinfo"), ";") {
		key, value, _ := strings.Cut(part, "=")
		number, err := strconv.ParseFloat(strings.TrimSpace(value), 64)
		if err != nil || number < 0 {
			continue
		}
		switch strings.TrimSpace(key) {
		case "upload":
			a.Up = int64(number)
		case "download":
			a.Down = int64(number)
		case "total":
			a.Total = int64(number)
		case "expire":
			a.Expires = int64(number)
		}
	}
	if routing, err := readRouting(note("routing")); err == nil && routing != nil {
		a.Routing = routing
	}
}

func plain(text string) string {
	if packed, found := strings.CutPrefix(text, "base64:"); found {
		if data, ok := fromBase64(packed); ok {
			text = string(data)
		}
	}
	text = strings.TrimSpace(text)
	if runes := []rune(text); len(runes) > 400 {
		text = string(runes[:400])
	}
	return text
}

func webAddress(text string) string {
	text = strings.TrimSpace(text)
	if at, err := url.Parse(text); err != nil || at.Host == "" || at.Scheme != "https" && at.Scheme != "http" {
		return ""
	}
	return text
}

// ProgressListener hears how much of a download is there. Returning false ends it.
type ProgressListener interface {
	Progress(done, total int64) bool
}

// Latest returns the tag of the latest release, and after a line break its SHA256SUMS. GitHub answers a request for a file of the latest
// release with the address of that release, which has the tag. Its API would say more, but it counts requests: behind one address of a VPN or
// of a mobile network others have used them up. After the repository gets another name GitHub leads to it from the old one, so only the host has to
// stay the same.
func (e *Engine) Latest(releases string, mozilla bool) (string, error) {
	return anyWay(e, func(dial dialFunc) (string, error) { return latest(releases, mozilla, dial) })
}

var releaseSums = regexp.MustCompile(`/download/(v?[0-9]+\.[0-9]+\.[0-9]+)/SHA256SUMS$`)

func latest(releases string, mozilla bool, dial dialFunc) (string, error) {
	tag := ""
	web := client(30*time.Second, mozilla, dial)
	web.CheckRedirect = func(next *http.Request, via []*http.Request) error {
		if len(via) > 8 {
			return errors.New("слишком много переадресаций")
		}
		if first := via[0].URL; tag == "" && next.URL.Scheme == first.Scheme && next.URL.Host == first.Host {
			if found := releaseSums.FindStringSubmatch(next.URL.Path); found != nil {
				tag = found[1]
			}
		}
		return nil
	}
	response, err := web.Get(releases + "/latest/download/SHA256SUMS")
	if err != nil {
		return "", err
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return "", fmt.Errorf("ошибка %d", response.StatusCode)
	}
	if tag == "" {
		return "", errors.New("нет выпуска")
	}
	body, err := io.ReadAll(io.LimitReader(response.Body, 64<<10))
	return tag + "\n" + string(body), err
}

// Download saves a file only if its SHA-256 is the expected one.
func (e *Engine) Download(address, path, sha string, mozilla bool, listener ProgressListener) error {
	_, err := anyWay(e, func(dial dialFunc) (bool, error) { return true, download(address, path, sha, mozilla, dial, listener) })
	return err
}

func download(address, path, sha string, mozilla bool, dial dialFunc, listener ProgressListener) error {
	response, err := client(30*time.Minute, mozilla, dial).Get(address)
	if err != nil {
		return err
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return fmt.Errorf("ошибка %d", response.StatusCode)
	}
	file, err := os.Create(path)
	if err != nil {
		return err
	}
	digest := sha256.New()
	err = copyWithProgress(io.MultiWriter(file, digest), response, listener)
	if closing := file.Close(); err == nil {
		err = closing
	}
	if err == nil && !strings.EqualFold(hex.EncodeToString(digest.Sum(nil)), sha) {
		err = errors.New("Файл повреждён при загрузке. Попробуйте ещё раз.")
	}
	if err != nil {
		_ = os.Remove(path)
	}
	return err
}

func copyWithProgress(to io.Writer, response *http.Response, listener ProgressListener) error {
	buffer := make([]byte, 128<<10)
	var done int64
	for {
		n, err := response.Body.Read(buffer)
		if n > 0 {
			if _, err := to.Write(buffer[:n]); err != nil {
				return err
			}
			done += int64(n)
			if listener != nil && !listener.Progress(done, response.ContentLength) {
				return errors.New("загрузка отменена")
			}
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}
