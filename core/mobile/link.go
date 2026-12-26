// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/url"
	"strconv"
	"strings"
)

// object is a piece of a configuration that is being put together.
type object = map[string]any

// Server is one line of the list. It carries everything that is needed to connect, so the app only stores it.
type Server struct {
	Name    string `json:"name"`
	Type    string `json:"type"` // as the user sees it
	Address string `json:"address"`
	Port    int    `json:"port"`

	// One of these three says how to get out.
	Outbound json.RawMessage `json:"outbound,omitempty"` // of sing-box
	Endpoint json.RawMessage `json:"endpoint,omitempty"` // of sing-box, for WireGuard
	Xray     json.RawMessage `json:"xray,omitempty"`     // a list of outbounds of Xray; the first one is the way out
	JSON     bool            `json:"json,omitempty"`     // the provider sends a configuration of Xray, not a link

	// What the provider wants to be handled in another way, for this server alone.
	Rules []Rule `json:"rules,omitempty"`
}

var errUnknownLink = errors.New("неизвестный тип ссылки")

// readLink understands the links that providers and other programs hand out.
func readLink(text string) (*Server, error) {
	text = strings.TrimSpace(text)
	scheme, rest, found := strings.Cut(text, "://")
	if !found {
		return nil, errUnknownLink
	}
	var server *Server
	var err error
	switch strings.ToLower(scheme) {
	case "vless":
		server, err = readVless(text)
	case "vmess":
		server, err = readVmess(text, rest)
	case "trojan":
		server, err = readTrojan(text)
	case "ss":
		server, err = readShadowsocks(rest)
	case "hysteria2", "hy2":
		server, err = readHysteria2(text)
	case "hysteria", "hy":
		server, err = readHysteria(text)
	case "tuic":
		server, err = readTuic(text)
	case "anytls":
		server, err = readAnyTLS(text)
	case "socks", "socks5", "socks4", "socks4a":
		server, err = readSocks(text, strings.ToLower(scheme))
	case "http+proxy", "https+proxy", "naive+https":
		return nil, errUnknownLink
	case "wireguard", "wg":
		server, err = readWireGuardLink(text)
	default:
		return nil, errUnknownLink
	}
	if err != nil {
		return nil, err
	}
	if server.Name == "" {
		server.Name = net.JoinHostPort(server.Address, strconv.Itoa(server.Port))
	}
	return server, nil
}

// link is a parsed address with the keys of its query in one spelling.
type link struct {
	user, password string
	host           string
	port           int
	portText       string
	name           string
	query          map[string]string
}

// parseLink does not use net/url for the whole text: providers put characters there that it refuses.
func parseLink(text string) (*link, error) {
	_, rest, _ := strings.Cut(text, "://")
	l := &link{query: map[string]string{}}
	rest, name, _ := strings.Cut(rest, "#")
	l.name = strings.TrimSpace(unescape(name))
	rest, query, _ := strings.Cut(rest, "?")
	for _, pair := range strings.FieldsFunc(query, func(r rune) bool { return r == '&' || r == ';' }) {
		key, value, _ := strings.Cut(pair, "=")
		key = strings.ToLower(unescape(key))
		if _, taken := l.query[key]; !taken {
			l.query[key] = strings.TrimSpace(unescape(value))
		}
	}
	if at := strings.LastIndex(rest, "@"); at >= 0 {
		user, password, _ := strings.Cut(rest[:at], ":")
		l.user, l.password = unescape(user), unescape(password)
		rest = rest[at+1:]
	}
	rest, _, _ = strings.Cut(rest, "/")
	if err := l.setHostPort(rest); err != nil {
		return nil, err
	}
	return l, nil
}

func (l *link) setHostPort(text string) error {
	host, port := text, ""
	switch {
	case strings.HasPrefix(text, "["):
		end := strings.Index(text, "]")
		if end < 0 {
			return errors.New("адрес сервера записан с ошибкой")
		}
		host, port = text[1:end], strings.TrimPrefix(text[end+1:], ":")
	case strings.Count(text, ":") == 1:
		host, port, _ = strings.Cut(text, ":")
	}
	l.host, l.portText = strings.TrimSpace(host), port
	if l.host == "" {
		return errors.New("в ссылке нет адреса сервера")
	}
	first := port
	if at := strings.IndexAny(port, ",-"); at >= 0 {
		first = port[:at]
	}
	if first == "" {
		l.port = 443
		return nil
	}
	number, err := strconv.Atoi(first)
	if err != nil || number < 1 || number > 65535 {
		return errors.New("порт сервера записан с ошибкой")
	}
	l.port = number
	return nil
}

func unescape(text string) string {
	if decoded, err := url.PathUnescape(text); err == nil {
		return decoded
	}
	return text
}

// get returns the first of the keys that says something.
func (l *link) get(keys ...string) string {
	for _, key := range keys {
		if value := l.query[key]; value != "" {
			return value
		}
	}
	return ""
}

func (l *link) isOn(keys ...string) bool { return isYes(l.get(keys...)) }

func isYes(text string) bool {
	switch strings.ToLower(text) {
	case "1", "true", "yes", "on":
		return true
	}
	return false
}

func list(text string) []string {
	var items []string
	for _, item := range strings.Split(text, ",") {
		if item = strings.TrimSpace(item); item != "" {
			items = append(items, item)
		}
	}
	return items
}

// fromBase64 takes either alphabet, with or without the signs at the end.
func fromBase64(text string) ([]byte, bool) {
	text = strings.Map(func(r rune) rune {
		switch r {
		case ' ', '\n', '\r', '\t':
			return -1
		case '-':
			return '+'
		case '_':
			return '/'
		}
		return r
	}, text)
	text = strings.TrimRight(text, "=")
	if text == "" {
		return nil, false
	}
	data, err := base64.RawStdEncoding.DecodeString(text)
	return data, err == nil
}

func (s *Server) setOutbound(value object) *Server {
	s.Outbound = mustJSON(value)
	return s
}

func mustJSON(value any) json.RawMessage {
	data, err := json.Marshal(value)
	if err != nil {
		panic(err) // only our own maps come here
	}
	return data
}

// ---- V2Ray family

// stream is what VLESS, VMess and Trojan have in common: the transport and its protection.
type stream struct {
	network    string // tcp, ws, grpc, http, httpupgrade, xhttp, kcp, quic
	headerHTTP bool   // a plain HTTP header in front of tcp
	host, path string
	service    string
	mode       string // of xhttp and grpc
	extra      string // of xhttp, JSON
	seed       string

	security    string // "", tls, reality
	sni         string
	alpn        []string
	fingerprint string
	insecure    bool
	publicKey   string
	shortID     string
	spider      string
	pqv         string
	ech         string
	pinned      string
}

func streamOf(l *link) stream {
	s := stream{
		network:     strings.ToLower(l.get("type", "net")),
		headerHTTP:  strings.EqualFold(l.get("headertype"), "http"),
		host:        l.get("host"),
		path:        l.get("path"),
		service:     l.get("servicename"),
		mode:        l.get("mode"),
		extra:       l.get("extra"),
		seed:        l.get("seed"),
		security:    strings.ToLower(l.get("security")),
		sni:         l.get("sni", "peer"),
		alpn:        list(l.get("alpn")),
		fingerprint: strings.ToLower(l.get("fp")),
		insecure:    l.isOn("allowinsecure", "insecure", "allow_insecure"),
		publicKey:   l.get("pbk"),
		shortID:     l.get("sid"),
		spider:      l.get("spx"),
		pqv:         l.get("pqv"),
		ech:         l.get("ech"),
		pinned:      l.get("pcs"),
	}
	s.normalize()
	return s
}

func (s *stream) normalize() {
	switch s.network {
	case "", "raw", "none":
		s.network = "tcp"
	case "h2":
		s.network = "http"
	case "splithttp":
		s.network = "xhttp"
	case "websocket":
		s.network = "ws"
	case "mkcp":
		s.network = "kcp"
	}
	if s.security == "none" {
		s.security = ""
	}
	if s.security == "xtls" {
		s.security = "tls"
	}
	if s.security == "reality" && s.fingerprint == "" {
		s.fingerprint = "chrome"
	}
	if s.network == "grpc" && s.service == "" {
		s.service = s.path
	}
}

// needsXray tells what only Xray can do.
func (s *stream) needsXray() bool {
	return s.network == "xhttp" || s.network == "kcp" || s.pqv != "" || (s.headerHTTP && s.security != "") ||
		strings.HasPrefix(s.service, "/") && s.network == "grpc" || s.pinned != "" || s.ech != "" && !strings.HasPrefix(s.ech, "AE")
}

func (s *stream) check() error {
	switch s.network {
	case "tcp", "ws", "grpc", "http", "httpupgrade", "xhttp", "kcp", "quic":
	default:
		return fmt.Errorf("неизвестный транспорт «%s»", s.network)
	}
	switch s.security {
	case "", "tls":
	case "reality":
		if s.publicKey == "" {
			return errors.New("в ссылке REALITY нет открытого ключа")
		}
	default:
		return fmt.Errorf("неизвестная защита «%s»", s.security)
	}
	return nil
}

// singTLS is the section "tls" of sing-box, or nil.
func (s *stream) singTLS(server string) object {
	if s.security == "" {
		return nil
	}
	tls := object{"enabled": true}
	name := s.sni
	if name == "" && s.security == "tls" {
		name = s.host
	}
	if name == "" && net.ParseIP(server) == nil {
		name = server
	}
	if name != "" {
		tls["server_name"] = firstOf(name)
	}
	if s.insecure {
		tls["insecure"] = true
	}
	if len(s.alpn) > 0 && s.network != "ws" && s.network != "httpupgrade" {
		tls["alpn"] = s.alpn
	}
	if s.fingerprint != "" && s.fingerprint != "none" {
		tls["utls"] = object{"enabled": true, "fingerprint": s.fingerprint}
	}
	if s.ech != "" {
		tls["ech"] = object{"enabled": true, "config": []string{"-----BEGIN ECH CONFIGS-----", s.ech, "-----END ECH CONFIGS-----"}}
	}
	if s.security == "reality" {
		reality := object{"enabled": true, "public_key": s.publicKey}
		if s.shortID != "" {
			reality["short_id"] = s.shortID
		}
		tls["reality"] = reality
	}
	return tls
}

func firstOf(text string) string {
	first, _, _ := strings.Cut(text, ",")
	return strings.TrimSpace(first)
}

// singTransport is the section "transport" of sing-box, or nil for plain TCP.
func (s *stream) singTransport() object {
	switch s.network {
	case "ws":
		path, early := earlyData(s.path)
		transport := object{"type": "ws", "path": path}
		if s.host != "" {
			transport["headers"] = object{"Host": firstOf(s.host)}
		}
		if early > 0 {
			transport["max_early_data"] = early
			transport["early_data_header_name"] = "Sec-WebSocket-Protocol"
		}
		return transport
	case "grpc":
		return object{"type": "grpc", "service_name": s.service}
	case "httpupgrade":
		transport := object{"type": "httpupgrade", "path": pathOr(s.path)}
		if s.host != "" {
			transport["host"] = firstOf(s.host)
		}
		return transport
	case "http":
		transport := object{"type": "http", "path": pathOr(s.path)}
		if s.host != "" {
			transport["host"] = list(s.host)
		}
		return transport
	case "quic":
		return object{"type": "quic"}
	case "tcp":
		if s.headerHTTP {
			transport := object{"type": "http", "method": "GET", "path": pathOr(firstOf(s.path))}
			if s.host != "" {
				transport["host"] = list(s.host)
			}
			return transport
		}
	}
	return nil
}

func pathOr(path string) string {
	if path == "" {
		return "/"
	}
	return path
}

// earlyData takes "?ed=2048" off a path: Xray writes it there.
func earlyData(path string) (string, int) {
	path = pathOr(path)
	base, query, found := strings.Cut(path, "?")
	if !found {
		return path, 0
	}
	values, err := url.ParseQuery(query)
	if err != nil || values.Get("ed") == "" {
		return path, 0
	}
	early, err := strconv.Atoi(values.Get("ed"))
	if err != nil || early <= 0 {
		return path, 0
	}
	values.Del("ed")
	if rest := values.Encode(); rest != "" {
		base += "?" + rest
	}
	return base, early
}

// xrayStream is "streamSettings" of Xray.
func (s *stream) xrayStream(server string) object {
	settings := object{"network": s.network}
	switch s.network {
	case "xhttp":
		xhttp := object{"path": pathOr(s.path)}
		if s.host != "" {
			xhttp["host"] = s.host
		}
		if s.mode != "" {
			xhttp["mode"] = s.mode
		}
		var extra map[string]any
		if json.Unmarshal([]byte(s.extra), &extra) == nil && len(extra) > 0 {
			xhttp["extra"] = extra
		}
		settings["xhttpSettings"] = xhttp
	case "ws":
		settings["wsSettings"] = object{"path": pathOr(s.path), "host": s.host}
	case "httpupgrade":
		settings["httpupgradeSettings"] = object{"path": pathOr(s.path), "host": s.host}
	case "grpc":
		settings["grpcSettings"] = object{"serviceName": s.service, "multiMode": s.mode == "multi", "authority": s.host}
	case "kcp":
		kcp := object{}
		if s.seed != "" {
			kcp["seed"] = s.seed
		}
		settings["kcpSettings"] = kcp
	case "tcp":
		if s.headerHTTP {
			request := object{"path": []string{pathOr(firstOf(s.path))}}
			if s.host != "" {
				request["headers"] = object{"Host": list(s.host)}
			}
			settings["tcpSettings"] = object{"header": object{"type": "http", "request": request}}
		}
	}
	name := s.sni
	if name == "" && s.security == "tls" {
		name = s.host
	}
	if name == "" && net.ParseIP(server) == nil {
		name = server
	}
	switch s.security {
	case "tls":
		tls := object{"serverName": firstOf(name)}
		if len(s.alpn) > 0 {
			tls["alpn"] = s.alpn
		}
		if s.fingerprint != "" && s.fingerprint != "none" {
			tls["fingerprint"] = s.fingerprint
		}
		if s.insecure && s.pinned == "" {
			tls["allowInsecure"] = true
		}
		if s.pinned != "" {
			tls["pinnedPeerCertSha256"] = s.pinned
		}
		if s.ech != "" {
			tls["echConfigList"] = s.ech
		}
		settings["security"], settings["tlsSettings"] = "tls", tls
	case "reality":
		reality := object{"serverName": firstOf(name), "publicKey": s.publicKey, "shortId": s.shortID, "fingerprint": s.fingerprint}
		if s.spider != "" {
			reality["spiderX"] = s.spider
		}
		if s.pqv != "" {
			reality["mldsa65Verify"] = s.pqv
		}
		settings["security"], settings["realitySettings"] = "reality", reality
	}
	return settings
}

func (s *stream) addTo(outbound object, server string) {
	if tls := s.singTLS(server); tls != nil {
		outbound["tls"] = tls
	}
	if transport := s.singTransport(); transport != nil {
		outbound["transport"] = transport
	}
}

func readVless(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	if l.user == "" {
		return nil, errors.New("в ссылке нет ключа пользователя")
	}
	return newVless(l.name, l.host, l.port, l.user, l.get("flow"), l.get("encryption"), l.get("packetencoding"), streamOf(l))
}

func newVless(name, host string, port int, uuid, flow, encryption, packets string, s stream) (*Server, error) {
	if err := s.check(); err != nil {
		return nil, err
	}
	if flow == "none" {
		flow = ""
	}
	server := &Server{Name: name, Type: "VLESS", Address: host, Port: port}
	encrypted := encryption != "" && !strings.EqualFold(encryption, "none")
	if encrypted || s.needsXray() || strings.HasSuffix(flow, "-udp443") {
		if !encrypted {
			encryption = "none"
		}
		settings := object{"address": host, "port": port, "id": uuid, "encryption": encryption}
		if flow != "" {
			settings["flow"] = flow
		}
		server.Xray = mustJSON([]any{object{
			"tag": "proxy", "protocol": "vless",
			"settings":       settings,
			"streamSettings": s.xrayStream(host),
		}})
		return server, nil
	}
	outbound := object{"type": "vless", "server": host, "server_port": port, "uuid": uuid}
	if flow != "" && s.security != "" && s.network == "tcp" {
		outbound["flow"] = flow
	}
	switch strings.ToLower(packets) {
	case "none":
		outbound["packet_encoding"] = ""
	case "packetaddr", "packet":
		outbound["packet_encoding"] = "packetaddr"
	default:
		outbound["packet_encoding"] = "xudp"
	}
	s.addTo(outbound, host)
	return server.setOutbound(outbound), nil
}

// flexible takes a number or a text, because programs write either.
type flexible string

func (f *flexible) UnmarshalJSON(data []byte) error {
	var value any
	if err := json.Unmarshal(data, &value); err != nil {
		return err
	}
	switch value := value.(type) {
	case string:
		*f = flexible(strings.TrimSpace(value))
	case float64:
		*f = flexible(strconv.FormatInt(int64(value), 10))
	case bool:
		*f = flexible(strconv.FormatBool(value))
	case []any:
		var items []string
		for _, item := range value {
			items = append(items, fmt.Sprint(item))
		}
		*f = flexible(strings.Join(items, ","))
	}
	return nil
}

func (f flexible) number() int {
	number, _ := strconv.Atoi(string(f))
	return number
}

func readVmess(text, rest string) (*Server, error) {
	packed, _, _ := strings.Cut(rest, "#")
	if data, ok := fromBase64(packed); ok && len(data) > 0 && data[0] == '{' {
		var v map[string]flexible
		if err := json.Unmarshal(data, &v); err != nil {
			return nil, errors.New("ссылка VMess повреждена")
		}
		get := func(key string) string { return string(v[key]) }
		s := stream{
			network: strings.ToLower(get("net")), headerHTTP: get("type") == "http", host: get("host"), path: get("path"),
			security: strings.ToLower(get("tls")), sni: get("sni"), alpn: list(get("alpn")), fingerprint: strings.ToLower(get("fp")),
			insecure:  isYes(get("allowInsecure")) || isYes(get("insecure")) || get("verify_cert") == "false",
			publicKey: get("pbk"), shortID: get("sid"), spider: get("spx"), pqv: get("pqv"), mode: get("mode"), extra: get("extra"),
		}
		s.normalize()
		if s.network == "xhttp" && s.mode == "" && get("type") != "none" {
			s.mode = get("type")
		}
		return newVmess(get("ps"), get("add"), v["port"].number(), get("id"), get("scy"), v["aid"].number(), s)
	}
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	return newVmess(l.name, l.host, l.port, l.user, l.get("encryption"), flexible(l.get("alterid", "aid")).number(), streamOf(l))
}

func newVmess(name, host string, port int, uuid, cipher string, alterID int, s stream) (*Server, error) {
	if host == "" || uuid == "" || port < 1 || port > 65535 {
		return nil, errors.New("в ссылке VMess нет адреса или ключа")
	}
	if err := s.check(); err != nil {
		return nil, err
	}
	cipher = strings.ToLower(cipher)
	switch cipher {
	case "none", "zero", "aes-128-gcm", "chacha20-poly1305", "aes-128-cfb":
	default:
		cipher = "auto"
	}
	server := &Server{Name: strings.TrimSpace(name), Type: "VMess", Address: host, Port: port}
	if s.needsXray() {
		server.Xray = mustJSON([]any{object{
			"tag": "proxy", "protocol": "vmess",
			"settings":       object{"address": host, "port": port, "id": uuid, "security": cipher},
			"streamSettings": s.xrayStream(host),
		}})
		return server, nil
	}
	outbound := object{"type": "vmess", "server": host, "server_port": port, "uuid": uuid, "security": cipher, "packet_encoding": "xudp"}
	if alterID > 0 {
		outbound["alter_id"] = alterID
	}
	s.addTo(outbound, host)
	return server.setOutbound(outbound), nil
}

func readTrojan(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	s := streamOf(l)
	if l.query["security"] == "" {
		s.security = "tls"
	}
	password := l.user
	if l.password != "" {
		password += ":" + l.password
	}
	return newTrojan(l.name, l.host, l.port, password, s)
}

func newTrojan(name, host string, port int, password string, s stream) (*Server, error) {
	if password == "" {
		return nil, errors.New("в ссылке Trojan нет пароля")
	}
	if err := s.check(); err != nil {
		return nil, err
	}
	server := &Server{Name: name, Type: "Trojan", Address: host, Port: port}
	if s.needsXray() {
		server.Xray = mustJSON([]any{object{
			"tag": "proxy", "protocol": "trojan",
			"settings":       object{"address": host, "port": port, "password": password},
			"streamSettings": s.xrayStream(host),
		}})
		return server, nil
	}
	outbound := object{"type": "trojan", "server": host, "server_port": port, "password": password}
	s.addTo(outbound, host)
	return server.setOutbound(outbound), nil
}

// ---- Shadowsocks

func readShadowsocks(rest string) (*Server, error) {
	body, name, _ := strings.Cut(rest, "#")
	body, query, _ := strings.Cut(body, "?")
	body = strings.TrimSuffix(body, "/")
	if !strings.Contains(body, "@") { // the old form packs the whole address
		data, ok := fromBase64(body)
		if !ok {
			return nil, errors.New("ссылка Shadowsocks повреждена")
		}
		body = string(data)
	}
	at := strings.LastIndex(body, "@")
	if at < 0 {
		return nil, errors.New("в ссылке Shadowsocks нет адреса")
	}
	secret := unescape(body[:at])
	if !strings.Contains(secret, ":") {
		data, ok := fromBase64(secret)
		if !ok {
			return nil, errors.New("в ссылке Shadowsocks нет пароля")
		}
		secret = string(data)
	}
	method, password, _ := strings.Cut(secret, ":")
	l := &link{}
	if err := l.setHostPort(body[at+1:]); err != nil {
		return nil, err
	}
	plugin := ""
	for _, pair := range strings.Split(query, "&") {
		if key, value, _ := strings.Cut(pair, "="); key == "plugin" {
			plugin = unescape(value)
		}
	}
	return newShadowsocks(strings.TrimSpace(unescape(name)), l.host, l.port, method, password, plugin)
}

func newShadowsocks(name, host string, port int, method, password, plugin string) (*Server, error) {
	if method == "" || password == "" {
		return nil, errors.New("в ссылке Shadowsocks нет шифра или пароля")
	}
	outbound := object{"type": "shadowsocks", "server": host, "server_port": port, "method": strings.ToLower(method), "password": password}
	if plugin != "" {
		program, options, _ := strings.Cut(plugin, ";")
		switch program {
		case "obfs-local", "simple-obfs":
			program = "obfs-local"
		case "v2ray-plugin":
		default:
			return nil, fmt.Errorf("неизвестный плагин Shadowsocks «%s»", program)
		}
		outbound["plugin"], outbound["plugin_opts"] = program, options
	}
	return (&Server{Name: name, Type: "Shadowsocks", Address: host, Port: port}).setOutbound(outbound), nil
}

// ---- over QUIC and others

func quicTLS(l *link, alpn ...string) object {
	tls := object{"enabled": true}
	name := l.get("sni", "peer")
	if name == "" && net.ParseIP(l.host) == nil {
		name = l.host
	}
	if name != "" {
		tls["server_name"] = name
	}
	if l.isOn("insecure", "allowinsecure", "allow_insecure") {
		tls["insecure"] = true
	}
	if own := list(l.get("alpn")); len(own) > 0 {
		alpn = own
	}
	if len(alpn) > 0 {
		tls["alpn"] = alpn
	}
	return tls
}

func readHysteria2(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	password := l.user
	if l.password != "" {
		password += ":" + l.password
	}
	outbound := object{"type": "hysteria2", "server": l.host, "server_port": l.port, "password": password, "tls": quicTLS(l, "h3")}
	ports := l.get("mport")
	if strings.ContainsAny(l.portText, ",-") {
		ports = l.portText
	}
	if hops := portHops(ports); len(hops) > 0 {
		outbound["server_ports"] = hops
		delete(outbound, "server_port")
	}
	if obfs := l.get("obfs"); obfs != "" && obfs != "none" {
		outbound["obfs"] = object{"type": obfs, "password": l.get("obfs-password", "obfspassword")}
	}
	return (&Server{Name: l.name, Type: "Hysteria2", Address: l.host, Port: l.port}).setOutbound(outbound), nil
}

// portHops turns "443,5000-6000" into the ranges of sing-box.
func portHops(text string) []string {
	var hops []string
	for _, item := range list(text) {
		from, to, isRange := strings.Cut(item, "-")
		if !isRange {
			to = from
		}
		hops = append(hops, from+":"+to)
	}
	return hops
}

func readHysteria(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	outbound := object{"type": "hysteria", "server": l.host, "server_port": l.port, "tls": quicTLS(l),
		"up_mbps": max(flexible(l.get("upmbps", "up")).number(), 10), "down_mbps": max(flexible(l.get("downmbps", "down")).number(), 50)}
	if auth := l.get("auth"); auth != "" {
		outbound["auth_str"] = auth
	}
	if obfs := l.get("obfsparam"); obfs != "" {
		outbound["obfs"] = obfs
	}
	return (&Server{Name: l.name, Type: "Hysteria", Address: l.host, Port: l.port}).setOutbound(outbound), nil
}

func readTuic(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	outbound := object{"type": "tuic", "server": l.host, "server_port": l.port, "uuid": l.user, "password": l.password, "tls": quicTLS(l, "h3")}
	if control := l.get("congestion_control", "congestioncontrol"); control != "" {
		outbound["congestion_control"] = control
	}
	if mode := l.get("udp_relay_mode"); mode == "native" || mode == "quic" {
		outbound["udp_relay_mode"] = mode
	}
	return (&Server{Name: l.name, Type: "TUIC", Address: l.host, Port: l.port}).setOutbound(outbound), nil
}

func readAnyTLS(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	s := streamOf(l)
	if s.security == "" {
		s.security = "tls"
	}
	if err := s.check(); err != nil {
		return nil, err
	}
	outbound := object{"type": "anytls", "server": l.host, "server_port": l.port, "password": l.user, "tls": s.singTLS(l.host)}
	return (&Server{Name: l.name, Type: "AnyTLS", Address: l.host, Port: l.port}).setOutbound(outbound), nil
}

func readSocks(text, scheme string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	if l.portText == "" {
		l.port = 1080
	}
	// Some programs pack "user:password".
	if l.password == "" && l.user != "" {
		if data, ok := fromBase64(l.user); ok && strings.Contains(string(data), ":") {
			l.user, l.password, _ = strings.Cut(string(data), ":")
		}
	}
	outbound := object{"type": "socks", "server": l.host, "server_port": l.port}
	switch scheme {
	case "socks4":
		outbound["version"] = "4"
	case "socks4a":
		outbound["version"] = "4a"
	}
	if l.user != "" {
		outbound["username"], outbound["password"] = l.user, l.password
	}
	return (&Server{Name: l.name, Type: "SOCKS", Address: l.host, Port: l.port}).setOutbound(outbound), nil
}

func readWireGuardLink(text string) (*Server, error) {
	l, err := parseLink(text)
	if err != nil {
		return nil, err
	}
	key := l.user
	if key == "" {
		key = l.get("privatekey", "private_key")
	}
	keepalive := flexible(l.get("keepalive", "persistentkeepalive")).number()
	return newWireGuard(l.name, l.host, l.port, wireGuard{
		privateKey: key, publicKey: l.get("publickey", "public_key", "peer_public_key"), preshared: l.get("presharedkey", "pre_shared_key"),
		addresses: list(l.get("address", "local_address", "ip")), reserved: list(l.get("reserved")), mtu: flexible(l.get("mtu")).number(),
		keepalive: keepalive,
	})
}

type wireGuard struct {
	privateKey, publicKey, preshared string
	addresses, reserved              []string
	mtu, keepalive                   int
}

func newWireGuard(name, host string, port int, w wireGuard) (*Server, error) {
	if w.privateKey == "" || w.publicKey == "" || len(w.addresses) == 0 {
		return nil, errors.New("в настройках WireGuard не хватает ключей или адреса")
	}
	for i, address := range w.addresses {
		if !strings.Contains(address, "/") {
			if strings.Contains(address, ":") {
				w.addresses[i] = address + "/128"
			} else {
				w.addresses[i] = address + "/32"
			}
		}
	}
	peer := object{"address": host, "port": port, "public_key": w.publicKey, "allowed_ips": []string{"0.0.0.0/0", "::/0"}}
	if w.preshared != "" {
		peer["pre_shared_key"] = w.preshared
	}
	if w.keepalive > 0 {
		peer["persistent_keepalive_interval"] = w.keepalive
	}
	if len(w.reserved) == 3 {
		var reserved []int
		for _, item := range w.reserved {
			reserved = append(reserved, flexible(item).number())
		}
		peer["reserved"] = reserved
	}
	endpoint := object{"type": "wireguard", "address": w.addresses, "private_key": w.privateKey, "peers": []any{peer}}
	if w.mtu > 0 {
		endpoint["mtu"] = w.mtu
	}
	return &Server{Name: name, Type: "WireGuard", Address: host, Port: port, Endpoint: mustJSON(endpoint)}, nil
}
