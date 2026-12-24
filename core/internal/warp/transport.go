// FenOsa · 2026-12-23 · GPL-3.0

package warp

import (
	"context"
	"net"
	"net/http"
	"net/url"
	"strconv"
	"time"

	tf "github.com/sagernet/sing-box/common/tlsfragment"
	C "github.com/sagernet/sing-box/constant"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json/badoption"
)

const (
	dialTimeout = 10 * time.Second
	keepAlive   = 30 * time.Second
	// Some providers hold a handshake back for five to ten seconds and then let it pass.
	handshakeTimeout = 10 * time.Second
)

// DialFunc opens the connections to the API.
type DialFunc func(ctx context.Context, network, address string) (net.Conn, error)

// TLSFragmentOptions split the TLS hello of a direct connection to the API. They do nothing behind a proxy, whose own
// outbound shapes what it sends.
type TLSFragmentOptions struct {
	Fragment       bool
	RecordFragment bool
	FallbackDelay  string
}

func newAPI(proxy string, fragment TLSFragmentOptions, dial DialFunc) (*api, error) {
	if dial == nil {
		dial = (&net.Dialer{Timeout: dialTimeout, KeepAlive: keepAlive}).DialContext
	}
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.TLSHandshakeTimeout = handshakeTimeout
	transport.DialContext = dial
	// Never the proxy of the environment, which may point back at FenOsa.
	transport.Proxy = nil
	switch {
	case proxy != "":
		proxyURL, err := url.Parse(proxy)
		if err != nil {
			return nil, E.Cause(err, "parse proxy")
		}
		transport.Proxy = http.ProxyURL(proxyURL)
	case fragment.Fragment || fragment.RecordFragment:
		fragmented, err := fragment.wrap(dial)
		if err != nil {
			return nil, err
		}
		transport.DialContext = fragmented
	}
	return &api{http: &http.Client{Transport: transport}}, nil
}

func (o TLSFragmentOptions) wrap(dial DialFunc) (DialFunc, error) {
	delay, err := o.fallbackDelay()
	if err != nil {
		return nil, err
	}
	return func(ctx context.Context, network, address string) (net.Conn, error) {
		conn, err := dial(ctx, network, address)
		if err != nil {
			return nil, err
		}
		// ctx limits only the wait for the hello's acknowledgement; net/http shakes hands under the same one.
		return tf.NewConn(conn, ctx, o.Fragment, o.RecordFragment, delay), nil
	}, nil
}

// fallbackDelay reads the delay with sing-box's own parser: "1d" has to mean the same here as in a config.
func (o TLSFragmentOptions) fallbackDelay() (time.Duration, error) {
	if o.FallbackDelay == "" {
		return C.TLSFragmentFallbackDelay, nil
	}
	var delay badoption.Duration
	if err := delay.UnmarshalJSON([]byte(strconv.Quote(o.FallbackDelay))); err != nil {
		return 0, E.Cause(err, "parse TLS fragment fallback delay")
	}
	if delay < 0 {
		return 0, E.New("invalid TLS fragment fallback delay: ", o.FallbackDelay)
	}
	return delay.Build(), nil
}
