// FenOsa · 2026-12-23 · GPL-3.0

package sysdns

import (
	"fmt"
	"net/netip"
	"regexp"
	"strings"
)

// An entry of "networksetup -listnetworkserviceorder" has two lines. The number is a * for a disabled service.
var serviceEntry = regexp.MustCompile(`(?m)^\((?:\d+|\*)\) (.+)\n\(Hardware Port: .*, Device: (.*)\)$`)

func parseServices(output string) []service {
	var services []service
	for _, entry := range serviceEntry.FindAllStringSubmatch(output, -1) {
		services = append(services, service{name: entry[1], device: entry[2]})
	}
	return services
}

// parseServers reads "networksetup -getdnsservers", which has an address in each line, or a sentence when there is none.
func parseServers(service, output string) ([]string, error) {
	var servers []string
	for line := range strings.Lines(output) {
		line = strings.TrimSpace(line)
		if _, err := netip.ParseAddr(line); err == nil {
			servers = append(servers, line)
		} else if !strings.HasPrefix(line, "There aren't any DNS Servers") {
			return nil, fmt.Errorf("read the DNS servers of %s: %s", service, output)
		}
	}
	return servers, nil
}

func setServersArguments(service string, servers []string) []string {
	if len(servers) == 0 {
		servers = []string{"Empty"}
	}
	return append([]string{"-setdnsservers", service}, servers...)
}

func redirectRule(port uint16) string {
	return fmt.Sprintf("rdr pass on lo0 inet proto { tcp udp } from any to %s port 53 -> %s port %d\n", Address, Address, port)
}
