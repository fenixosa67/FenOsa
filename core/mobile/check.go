// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"FenOsaCore/internal/boxmain"
	_ "FenOsaCore/internal/distro/all"
	"FenOsaCore/internal/xray"
)

// checkConfig builds a box from the configuration and throws it away.
func checkConfig(config []byte) error { return boxmain.Check(config) }

// startXray runs the outbounds of one server for a test and returns the way in and the function that ends it.
func startXray(server *Server) (*bridge, func(), error) {
	in, err := newBridge()
	if err != nil {
		return nil, nil, err
	}
	config, err := xrayConfig(server, in)
	if err != nil {
		return nil, nil, err
	}
	instance, err := xray.StartProbe(config, nil)
	if err != nil {
		return nil, nil, err
	}
	return in, func() { _ = instance.Close() }, nil
}

// Check says what is wrong with a server, or nothing.
func Check(server string) string {
	document := readDocument([]byte(server))
	if len(document.Servers) == 0 {
		return document.Problem
	}
	return checkServer(document.Servers[0])
}

func checkServer(server *Server) string {
	var in *bridge
	if len(server.Xray) > 0 {
		in = &bridge{port: 1, user: "u", password: "p"}
		config, err := xrayConfig(server, in)
		if err == nil {
			err = xray.CheckXrayConfig(config)
		}
		if err != nil {
			return err.Error()
		}
	}
	outbound, endpoint, err := way(server, proxyTag, in)
	if err == nil {
		err = checkWay(outbound, endpoint)
	}
	if err != nil {
		return err.Error()
	}
	return ""
}
