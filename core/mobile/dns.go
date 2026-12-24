// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"context"
	"errors"
	"net/netip"
	"strings"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/dns"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"

	mDNS "github.com/miekg/dns"
)

// phoneDNS is the DNS of the network that the phone is in. Go cannot find it on Android by itself.
type phoneDNS struct {
	dns.TransportAdapter
	platform Platform
}

var _ adapter.DNSTransport = (*phoneDNS)(nil)

func registerPhoneDNS(registry *dns.TransportRegistry, platform Platform) {
	dns.RegisterTransport[option.LocalDNSServerOptions](registry, C.DNSTypeLocal,
		func(_ context.Context, _ log.ContextLogger, tag string, options option.LocalDNSServerOptions) (adapter.DNSTransport, error) {
			return &phoneDNS{dns.NewTransportAdapterWithLocalOptions(C.DNSTypeLocal, tag, options), platform}, nil
		})
}

func (d *phoneDNS) Start(adapter.StartStage, *adapter.Scope) error { return nil }
func (d *phoneDNS) Close() error                                   { return nil }
func (d *phoneDNS) Reset()                                         {}

func (d *phoneDNS) Exchange(ctx context.Context, message *mDNS.Msg) (*mDNS.Msg, error) {
	if len(message.Question) == 0 {
		return nil, errors.New("an empty question")
	}
	question := message.Question[0]
	var family int32
	switch question.Qtype {
	case mDNS.TypeA:
		family = 4
	case mDNS.TypeAAAA:
		family = 6
	default: // Android answers only about addresses; "nothing of that kind" lets the app go on
		return dns.FixedResponse(message.Id, question, nil, C.DefaultDNSTTL), nil
	}
	type answer struct {
		addresses []netip.Addr
		err       error
	}
	answers := make(chan answer, 1)
	go func() {
		text, err := d.platform.Lookup(family, strings.TrimSuffix(question.Name, "."))
		answers <- answer{addressesIn(text), err}
	}()
	select {
	case found := <-answers:
		if found.err != nil {
			return nil, found.err
		}
		return dns.FixedResponse(message.Id, question, found.addresses, C.DefaultDNSTTL), nil
	case <-ctx.Done():
		return nil, ctx.Err()
	}
}

func (d *phoneDNS) ExchangeAsync(ctx context.Context, message *mDNS.Msg, callback func(*mDNS.Msg, error)) {
	go func() { callback(d.Exchange(ctx, message)) }()
}
