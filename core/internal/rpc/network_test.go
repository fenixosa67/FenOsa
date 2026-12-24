// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"bytes"
	"testing"
	"testing/synctest"
	"time"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
)

func TestConfiguredMark(t *testing.T) {
	tests := []struct {
		config string
		want   uint32
	}{
		{``, 0},
		{`{}`, 0},
		{`{"inbounds":[{"type":"mixed","auto_redirect":true}]}`, 0},
		{`{"inbounds":[{"type":"tun"}]}`, 0},
		{`{"inbounds":[{"type":"tun","auto_redirect":true}]}`, tun.DefaultAutoRedirectOutputMark},
		{`{"inbounds":[{"type":"tun","auto_redirect":true,"auto_redirect_output_mark":77}]}`, 77},
		{`{"inbounds":[{"type":"tun","auto_redirect":true,"auto_redirect_output_mark":"0x10"}]}`, 16},
		{`{"inbounds":[7,{"type":"tun","auto_redirect":"?"},{"type":"tun"},{"type":"tun","auto_redirect":true,"auto_redirect_output_mark":5}]}`, 5},
	}
	for _, test := range tests {
		if got := configuredMark([]byte(test.config)); got != test.want {
			t.Errorf("%s: %d, want %d", test.config, got, test.want)
		}
	}
}

func TestSetMark(t *testing.T) {
	tests := []struct {
		name    string
		options option.Options
		mark    uint32
		want    option.FwMark
	}{
		{"nothing to mark", option.Options{}, 0, 0},
		{"no route part", option.Options{}, 9, 9},
		{"a mark of its own", option.Options{Route: &option.RouteOptions{DefaultMark: 3}}, 9, 3},
		{"with a Tun", option.Options{Inbounds: []option.Inbound{{Type: C.TypeMixed}, {Type: C.TypeTun}}}, 9, 0},
	}
	for _, test := range tests {
		setMark(&test.options, test.mark)
		var got option.FwMark
		if test.options.Route != nil {
			got = test.options.Route.DefaultMark
		}
		if got != test.want {
			t.Errorf("%s: %d, want %d", test.name, got, test.want)
		}
	}
}

func TestForwardingWatch(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		var output bytes.Buffer
		adapter, looks := "Wi-Fi", 0
		watch := startForwardingWatch(&output, func() string {
			looks++
			return adapter
		})
		synctest.Wait()
		// The window looks for this text.
		if got := output.String(); got != "IPv4 forwarding is enabled on the Tun egress adapter: Wi-Fi\n" {
			t.Errorf("at the start: %q", got)
		}

		output.Reset()
		for range 3 { // a storm of changes, and nothing new after it
			watch.changed()
			time.Sleep(settleTime / 2)
		}
		time.Sleep(settleTime)
		synctest.Wait()
		if looks != 2 || output.Len() != 0 {
			t.Errorf("%d looks, output %q", looks, output.String())
		}

		adapter = ""
		watch.changed()
		time.Sleep(settleTime)
		synctest.Wait()
		if got := output.String(); got != "IPv4 forwarding is disabled again on the Tun egress adapter: Wi-Fi\n" {
			t.Errorf("at the end: %q", got)
		}

		adapter = "Ethernet"
		watch.changed()
		watch.stop()
		watch.changed()
		time.Sleep(2 * settleTime)
		if looks != 3 {
			t.Errorf("%d looks after the stop", looks-3)
		}
	})
}
