// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

// domainAccounts is how the identifier of everything that belongs to a domain begins.
const domainAccounts = 21

// isDomainAdministrators looks at the numbers of an S-1-5-21-<domain>-<group> identifier. Windows cannot be asked for
// these groups without knowing the domain.
func isDomainAdministrators(parts []uint32) bool {
	if len(parts) < 2 || parts[0] != domainAccounts {
		return false
	}
	switch parts[len(parts)-1] {
	case 512, // Domain Admins
		518, // Schema Admins
		519, // Enterprise Admins
		520: // Group Policy Creator Owners
		return true
	}
	return false
}
