// FenOsa · 2026-12-24 · GPL-3.0

// Package mobile is the engine of Feno for Android: it reads subscriptions, writes the configuration and runs the
// tunnel. The app itself, in the folder android, is only the screens and what Android wants to be asked in Java.
//
// gomobile turns the exported names into Java. It knows few types, so everything larger travels as JSON.
package mobile

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"

	"FenOsaCore/internal/limits"
	"FenOsaCore/internal/memory"
	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/xray"

	box "github.com/sagernet/sing-box"
	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	sJSON "github.com/sagernet/sing/common/json"
	"github.com/sagernet/sing/service"
	"github.com/sagernet/sing/service/filemanager"
)

// folder keeps what the engine downloads.
var folder string

// Setup comes before everything else.
func Setup(dataFolder string) error {
	folder = dataFolder
	return os.MkdirAll(dataFolder, 0o700)
}

// Version names the engine.
func Version() string { return C.Version }

// ReadDocument reads servers from the answer of a provider, from a file or from the clipboard.
func ReadDocument(content []byte) string { return string(mustJSON(readDocument(content))) }

// ReadSite turns an address into an entry of a list, for instance "domain_suffix:example.com".
func ReadSite(text string, exact bool) (string, error) { return site(text, exact) }

// Engine runs one connection at a time.
type Engine struct {
	platform Platform

	mu      sync.Mutex // held while a connection starts or stops
	running *running
	stop    context.CancelFunc // ends a start that is under way

	stateMu sync.Mutex
	phone   *phone
	lines   []string
}

type running struct {
	*box.Box
	ctx    context.Context
	cancel context.CancelFunc
	stack  *xray.Stack
	free   func() // ends the limits of the user
}

func (r *running) Context() context.Context { return r.ctx }

func (r *running) close() {
	if r.free != nil {
		r.free()
	}
	r.cancel()
	_ = r.Box.Close()
	r.stack.Close()
}

// NewEngine takes nil for the platform in tests, which use no tunnel.
func NewEngine(platform Platform) *Engine { return &Engine{platform: platform} }

// newBridges finds free ports for the ways into Xray. All are taken before the first is free again, so none comes twice.
func newBridges(count int) ([]*bridge, error) {
	bridges := make([]*bridge, count)
	for i := range bridges {
		listener, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil {
			return nil, err
		}
		defer listener.Close()
		secret := make([]byte, 16)
		if _, err := rand.Read(secret); err != nil {
			return nil, err
		}
		bridges[i] = &bridge{port: listener.Addr().(*net.TCPAddr).Port, user: "feno", password: hex.EncodeToString(secret)}
	}
	return bridges, nil
}

// emptySet returns a file with a set of no rules.
func emptySet() string {
	if folder == "" {
		return ""
	}
	path := filepath.Join(folder, "empty.srs")
	// The signature, version 1, and "no rules" packed by zlib.
	content := []byte("SRS\x01\x78\xda\x63\x00\x00\x00\x01\x00\x01")
	if old, err := os.ReadFile(path); err == nil && string(old) == string(content) {
		return path
	}
	if os.WriteFile(path, content, 0o600) != nil {
		return ""
	}
	return path
}

func (e *Engine) parse(text string) (*request, *bridge, string, error) {
	r := &request{}
	if err := json.Unmarshal([]byte(text), r); err != nil {
		return nil, nil, "", err
	}
	if r.Server == nil {
		return nil, nil, "", errors.New("сервер не выбран")
	}
	var way *bridge
	if len(r.Server.Xray) > 0 {
		ways, err := newBridges(1)
		if err != nil {
			return nil, nil, "", err
		}
		way = ways[0]
	}
	config, err := (&builder{request: r, bridge: way, emptySet: emptySet()}).build()
	return r, way, config, err
}

// ShowConfig returns what Start would run, without the bridge's password being of any use.
func (e *Engine) ShowConfig(text string) (string, error) {
	_, _, config, err := e.parse(text)
	return config, err
}

// Start connects. What ran before ends first.
func (e *Engine) Start(text string) error {
	e.mu.Lock()
	defer e.mu.Unlock()
	e.end()
	r, way, config, err := e.parse(text)
	if err != nil {
		return err
	}
	e.stateMu.Lock()
	e.lines = nil
	e.stateMu.Unlock()
	memory.SetLimit(r.Memory)
	next, err := e.create(config, r.Server, way, r.idle())
	if err != nil {
		return err
	}
	if traffic := service.PtrFromContext[trafficcontrol.Manager](next.ctx); traffic != nil {
		next.free = limits.Limits{TCP: r.TCP, UDP: r.UDP, Idle: r.idle()}.Enforce(traffic)
	}
	e.running = next
	return nil
}

// create starts a box. Without a server it is one for tests, which can run beside the connection.
func (e *Engine) create(config string, server *Server, way *bridge, idle time.Duration) (*running, error) {
	ctx, cancel := context.WithCancel(context.Background())
	e.stateMu.Lock()
	e.stop = cancel
	e.stateMu.Unlock()
	ctx = filemanager.WithDefault(ctx, folder, folder, os.Getuid(), os.Getgid())
	dnsRegistry := include.DNSTransportRegistry()
	if e.platform != nil {
		registerPhoneDNS(dnsRegistry, e.platform)
	}
	ctx = box.Context(ctx, include.InboundRegistry(), include.OutboundRegistry(), include.EndpointRegistry(),
		dnsRegistry, include.ServiceRegistry(), include.CertificateProviderRegistry())
	if e.platform != nil {
		p := &phone{platform: e.platform}
		e.stateMu.Lock()
		e.phone = p
		e.stateMu.Unlock()
		service.MustRegister[adapter.PlatformInterface](ctx, p)
	}
	stack := &xray.Stack{}
	next := &running{ctx: ctx, cancel: cancel, stack: stack}
	fail := func(err error) (*running, error) {
		cancel()
		if next.Box != nil {
			_ = next.Box.Close()
		}
		stack.Close()
		return nil, err
	}
	options, err := sJSON.UnmarshalExtendedContext[option.Options](ctx, []byte(config))
	if err != nil {
		return fail(E.Cause(err, "настройки"))
	}
	if way != nil {
		xrayText, err := xrayConfig(server, way, idle)
		if err != nil {
			return fail(err)
		}
		if err := stack.Start(xray.StackOptions{NeedXray: true, Config: xrayText, DNSStrategy: "UseIP"}); err != nil {
			return fail(E.Cause(err, "Xray"))
		}
	}
	settings := box.Options{Context: ctx, Options: options}
	if server != nil { // with a writer sing-box also opens its cache file, and only one box can have that
		settings.PlatformLogWriter = logWriter{e}
	}
	next.Box, err = box.New(settings)
	if err != nil {
		return fail(err)
	}
	stack.PublishBoxContext(ctx)
	if needsPlain {
		service.FromContext[adapter.Router](ctx).AppendTracker(plainTracker{})
	}
	if err := next.Box.Start(); err != nil {
		return fail(err)
	}
	return next, nil
}

// Cancel does not wait: it makes a start that is under way return soon. Stop has to follow.
func (e *Engine) Cancel() {
	e.stateMu.Lock()
	defer e.stateMu.Unlock()
	if e.stop != nil {
		e.stop()
	}
}

// Stop ends the connection, also one that is only starting.
func (e *Engine) Stop() {
	e.Cancel()
	e.mu.Lock()
	defer e.mu.Unlock()
	e.end()
}

func (e *Engine) end() {
	if e.running != nil {
		e.running.close()
		e.running = nil
	}
	e.stateMu.Lock()
	e.phone, e.stop = nil, nil
	e.stateMu.Unlock()
}

// NetworkChanged comes from the app: the phone uses another network now. index is -1 when there is none.
func (e *Engine) NetworkChanged(index int32) {
	e.stateMu.Lock()
	p := e.phone
	e.stateMu.Unlock()
	if p != nil && p.monitor != nil && p.networks != nil {
		p.monitor.changed(int(index))
	}
}

// ---- log

type logWriter struct{ engine *Engine }

func (w logWriter) WriteMessage(level log.Level, message string) {
	if level > log.LevelWarn {
		return
	}
	w.engine.note(log.FormatLevel(level) + " " + message)
}

const keptLines = 300

var colors = regexp.MustCompile("\x1b\\[[0-9;]*m")

func (e *Engine) note(line string) {
	line = colors.ReplaceAllString(line, "")
	e.stateMu.Lock()
	defer e.stateMu.Unlock()
	e.lines = append(e.lines, time.Now().Format("15:04:05 ")+line)
	if len(e.lines) > keptLines {
		e.lines = slices.Clone(e.lines[len(e.lines)-keptLines:])
	}
}

// Log returns the last lines.
func (e *Engine) Log() string {
	e.stateMu.Lock()
	defer e.stateMu.Unlock()
	return strings.Join(e.lines, "\n")
}

// ---- what goes on

// Traffic returns the bytes since the start: {"up":…,"down":…} of the server alone.
func (e *Engine) Traffic() string {
	var up, down int64
	if traffic := e.traffic(); traffic != nil {
		up, down = traffic.TotalOutbound(proxyTag)
	}
	return fmt.Sprintf(`{"up":%d,"down":%d}`, up, down)
}

func (e *Engine) traffic() *trafficcontrol.Manager {
	if !e.mu.TryLock() { // a start or a stop is under way
		return nil
	}
	defer e.mu.Unlock()
	if e.running == nil {
		return nil
	}
	return service.PtrFromContext[trafficcontrol.Manager](e.running.ctx)
}

type connection struct {
	App   string `json:"app"`
	Where string `json:"where"`
	VPN   bool   `json:"vpn"`
	Time  int64  `json:"time"`
	Up    int64  `json:"up"`
	Down  int64  `json:"down"`
	Open  bool   `json:"open"`
}

// Connections says who went where and which way, the latest first.
func (e *Engine) Connections() string {
	connections := []connection{}
	if traffic := e.traffic(); traffic != nil {
		closed := traffic.ClosedConnections()
		for i, item := range slices.Concat(closed, traffic.Connections()) {
			about := &item.Metadata
			c := connection{Where: about.Domain, VPN: item.Outbound == proxyTag, Time: item.CreatedAt.UnixMilli(),
				Up: item.Upload.Load(), Down: item.Download.Load(),
				Open: i >= len(closed)} // ClosedAt of a live one may be written right now
			if c.Where == "" {
				c.Where = about.Destination.String()
			}
			if owner := about.ProcessInfo; owner != nil && len(owner.PackageNames) > 0 {
				c.App = owner.PackageNames[0]
			}
			connections = append(connections, c)
		}
	}
	slices.SortStableFunc(connections, func(a, b connection) int { return int(b.Time - a.Time) })
	if len(connections) > 200 {
		connections = connections[:200]
	}
	return string(mustJSON(connections))
}

// Ping asks for the address through the running connection and returns the milliseconds.
func (e *Engine) Ping(address string, timeoutMs int32) (int32, error) {
	e.mu.Lock()
	now := e.running
	e.mu.Unlock()
	if now == nil {
		return 0, errors.New("нет подключения")
	}
	results := probe.BatchURLTest(probe.LiveInstance(now.ctx), now, []string{proxyTag}, address, 1, false, time.Duration(timeoutMs)*time.Millisecond)
	ms, err := milliseconds(results[0])
	if err != nil {
		e.note("warn no answer through the server: " + err.Error())
	}
	return ms, err
}

func milliseconds(result *probe.URLTestResult) (int32, error) {
	if result.Error != nil {
		return 0, result.Error
	}
	return int32(max(result.Duration.Milliseconds(), 1)), nil
}
