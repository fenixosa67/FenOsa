// FenOsa · 2026-12-23 · GPL-3.0

// Package vpnauth shows the state of the openvpn, openconnect and ikev2 endpoints of a running box and passes the
// user's answers to their sign-in questions on. The JSON names are those of libcore.proto.
package vpnauth

import "github.com/sagernet/sing-box/adapter"

// StateError is the state of an endpoint that has given up, the same word for all three protocols.
const StateError = adapter.OpenVPNStateError

// Kinds of openconnect challenges. OpenVPN names its kinds itself: credentials, secret, message or open-url.
const (
	KindForm    = "form"
	KindBrowser = "browser"
)

// Status is the state of one endpoint. What follows AuthFailed describes the tunnel and is empty without one.
type Status struct {
	Tag string `json:"tag"`
	// connecting, auth-pending, connected or error.
	State     string `json:"state,omitempty"`
	Error     string `json:"error,omitempty"`
	Connected bool   `json:"connected"`
	// The server refused the login. Credentials from the config are never asked for again.
	AuthFailed     bool     `json:"auth_failed,omitempty"`
	IPv4           []string `json:"ipv4,omitempty"`
	IPv6           []string `json:"ipv6,omitempty"`
	DNS            []string `json:"dns,omitempty"`
	MTU            int32    `json:"mtu,omitempty"`
	ConnectedSince int64    `json:"connected_since,omitempty"`
	Server         string   `json:"server,omitempty"`
	// The network of the tunnel for openvpn, the transport under it for the other two.
	Network        string     `json:"network,omitempty"`
	Routes         []string   `json:"routes,omitempty"`
	ExcludedRoutes []string   `json:"excluded_routes,omitempty"`
	SearchDomains  []string   `json:"search_domains,omitempty"`
	Cipher         string     `json:"cipher,omitempty"`
	Challenge      *Challenge `json:"challenge,omitempty"`
}

// Challenge is a question to the user. The endpoint waits until it is answered with Submit or given up with Cancel.
type Challenge struct {
	EndpointTag string `json:"endpoint_tag"`
	ID          string `json:"id"`
	Kind        string `json:"kind,omitempty"`
	Username    string `json:"username,omitempty"`
	Message     string `json:"message,omitempty"`
	Banner      string `json:"banner,omitempty"`
	Error       string `json:"error,omitempty"`
	URL         string `json:"url,omitempty"`
	// Unset for a secret answer, which the window must hide.
	Echo bool `json:"echo,omitempty"`
	// Unix seconds, 0 for none.
	Deadline int64   `json:"deadline,omitempty"`
	Fields   []Field `json:"fields,omitempty"`
}

// Field is one input of an openconnect form; its Kind is text, password, select or hidden.
type Field struct {
	SubmissionKey string   `json:"submission_key,omitempty"`
	Name          string   `json:"name,omitempty"`
	Label         string   `json:"label,omitempty"`
	Kind          string   `json:"kind,omitempty"`
	Value         string   `json:"value,omitempty"`
	Options       []Choice `json:"options,omitempty"`
}

type Choice struct {
	Value string `json:"value,omitempty"`
	Label string `json:"label,omitempty"`
}

// Answer to a challenge. OpenVPN reads the first three, openconnect the form values by submission key. An empty answer
// confirms a message.
type Answer struct {
	Username   string            `json:"username,omitempty"`
	Password   string            `json:"password,omitempty"`
	Secret     string            `json:"secret,omitempty"`
	FormValues map[string]string `json:"form_values,omitempty"`
}
