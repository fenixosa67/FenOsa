// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import "FenOsaCore/internal/pfctl"

// system is everything the keeper needs from macOS. The tests have a make-believe one.
type system interface {
	pid() int
	// alive tells whether pid is another running core.
	alive(pid int) bool

	services() ([]service, error)
	servers(service string) ([]string, error)
	setServers(service string, servers []string) error

	hasAlias() bool
	addAlias() error
	removeAlias() error
	// canListen tries whether Address can be used on port 53 directly.
	canListen() error

	// reserve finds a port of Address for the redirect to lead to.
	reserve() (target, error)
	enableFilter() (pfctl.Reference, error)
	filterEnabled() (bool, error)
	releaseFilter(pfctl.Reference) error
	loadRedirect(port uint16) error
	redirectLoaded() (bool, error)
	flushRedirect() error

	// exclusively keeps other cores away from the record while work runs.
	exclusively(work func() error) error
	readRecord() (record, error)
	writeRecord(record) error
	removeRecord() error
}

// target holds the port until it is closed.
type target interface {
	port() uint16
	// check sends something to port 53 and expects it to arrive here, and the answer to find its way back.
	check() error
	close()
}

// service is one of the entries in the network settings. The device is empty for some, such as other VPNs.
type service struct {
	name   string
	device string
}

// record is what has been changed, in the form it has on disk. Services holds the DNS servers they had before.
type record struct {
	PID      int                 `json:"pid"`
	Alias    bool                `json:"alias,omitempty"`
	Services map[string][]string `json:"services,omitempty"`
	Redirect bool                `json:"redirect,omitempty"`
	Token    string              `json:"token,omitempty"`
	TokenPID string              `json:"tokenPid,omitempty"`
}

func (r *record) reference() pfctl.Reference { return pfctl.Reference{Token: r.Token, PID: r.TokenPID} }

func (r *record) setReference(ref pfctl.Reference) { r.Token, r.TokenPID = ref.Token, ref.PID }

func (r *record) remember(service string, servers []string) {
	if r.Services == nil {
		r.Services = map[string][]string{}
	}
	r.Services[service] = servers
}

// settled: what else a record can hold needs no second try.
func (r *record) settled() bool { return len(r.Services) == 0 && !r.Redirect }
