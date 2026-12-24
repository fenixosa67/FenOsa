// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"errors"
	"fmt"
	"log"
	"os"
	"slices"

	"FenOsaCore/internal/capcheck"

	"github.com/sagernet/nftables"
	"golang.org/x/sys/unix"
)

// ownedTable is NFT_TABLE_F_OWNER. Only the socket that made such a table can change it, and the kernel deletes the table
// when that socket closes, so also when the guard dies.
const ownedTable = 0x2

const (
	textOwnership = "the kill switch needs Linux 5.12 or newer (nftables table ownership)"
	textLabels    = "the kill switch needs nftables conntrack labels in the kernel (CONFIG_NFT_CT and CONFIG_NF_CONNTRACK_LABELS)"
	textNoSetuid  = "this installation gives the core capabilities instead of root; the kill switch needs the setuid-root core so the core can switch to the guard group"
	textResolver  = "the system DNS server %v is on the local network and the kill switch blocks DNS to it; in Tun mode use systemd-resolved (FenOsa points it at the tunnel) or a DNS server outside the LAN"
)

// nftWall blocks with a table of nftables.
type nftWall struct {
	conn  *nftables.Conn
	table *nftables.Table
	// sent is set as soon as the kernel may have the table.
	sent bool
	// unsure is set while the last check did not work.
	unsure bool
}

func newWall() (wall, error) {
	if os.Geteuid() == 0 {
		return &nftWall{}, nil
	}
	if able, _ := capcheck.HoldsNetAdmin(); able {
		return nil, fail(codeUnsupported, textNoSetuid)
	}
	return nil, fail(codePrivilege, "the kill switch needs the core to have root privileges")
}

func (w *nftWall) raise(settings *settings) ([]string, error) {
	w.table = ownTable("")
	rules, err := newNFTRules(w.table, settings)
	if err != nil {
		return nil, fail(codeInternal, "build the kill switch rules: %w", err)
	}
	if w.conn, err = nftables.New(nftables.AsLasting()); err != nil {
		return nil, explainNFT("open the nftables socket", err)
	}
	// A first question, to find out whether there is nftables at all. A whole batch would get one error as the answer,
	// where the library waits for one answer to each part.
	if _, err = w.conn.ListTablesOfFamily(nftables.TableFamilyINet); err != nil {
		return nil, explainNFT("list the nftables tables", err)
	}
	if err = rules.queue(w.conn); err != nil {
		return nil, fail(codeInternal, "queue the kill switch rules: %w", err)
	}
	// Before sending: the kernel may take the rules although reading its answer fails.
	w.sent = true
	if err = w.conn.Flush(); err != nil {
		return nil, explainInstall(err)
	}
	// A kernel that does not know the flag may have ignored it.
	table, err := w.conn.ListTableOfFamily(w.table.Name, nftables.TableFamilyINet)
	if err != nil {
		return nil, fail(codeInternal, "read back the kill switch table: %w", err)
	}
	if table.Flags&ownedTable == 0 {
		return nil, fail(codeUnsupported, textOwnership)
	}
	log.Printf("guard: nftables table inet %s armed", w.table.Name)
	return resolverWarning(), nil
}

func resolverWarning() []string {
	content, err := os.ReadFile("/etc/resolv.conf")
	if err != nil {
		return nil
	}
	resolvers := lanResolvers(string(content))
	if len(resolvers) == 0 {
		return nil
	}
	return []string{fmt.Sprintf(textResolver, resolvers)}
}

func ownTable(suffix string) *nftables.Table {
	return &nftables.Table{
		Name:   fmt.Sprintf("fenosa-guard-%d%s", os.Getpid(), suffix),
		Family: nftables.TableFamilyINet,
		Flags:  ownedTable,
	}
}

func (w *nftWall) lower() {
	if w.conn == nil {
		return
	}
	if w.sent {
		w.conn.DelTable(w.table)
		if err := w.conn.Flush(); err != nil && !errors.Is(err, unix.ENOENT) {
			log.Printf("guard: delete nftables table %s: %v", w.table.Name, err)
		}
		w.sent = false
	}
	_ = w.conn.CloseLasting()
	w.conn = nil
}

func (w *nftWall) duties() []duty { return []duty{{do: w.check}} }

// check ends the guard only when the table is gone for certain. A question that fails says nothing about it.
func (w *nftWall) check() (string, error) {
	table, err := w.conn.ListTableOfFamily(w.table.Name, nftables.TableFamilyINet)
	gone := errors.Is(err, unix.ENOENT)
	if err != nil && !gone {
		if !w.unsure {
			log.Printf("guard: nftables check failed: %v", err)
		}
		w.unsure = true
		return "", nil
	}
	w.unsure = false
	if gone || table.Flags&ownedTable == 0 {
		return "", fail(codeTampered, "the kill switch nftables table was removed")
	}
	return "", nil
}

// explainInstall finds out what this kernel cannot do, by trying it out in a table of its own.
func explainInstall(err error) error {
	if isOneOf(err, unix.EPERM, unix.EACCES) {
		return fail(codePrivilege, "install the kill switch rules: %w", err)
	}
	log.Printf("guard: install the kill switch rules: %v", err)
	ownership := try()
	if isOneOf(ownership, unix.EOPNOTSUPP, unix.EINVAL) {
		return fail(codeUnsupported, textOwnership)
	}
	if ownership == nil && isOneOf(try(connectionLabelled(), labelConnection()), unix.EOPNOTSUPP, unix.ENOENT) {
		return fail(codeUnsupported, textLabels)
	}
	return fail(codeInternal, "install the kill switch rules: %w", err)
}

// try makes a table with these rules and deletes it in the same batch. It needs a socket of its own: after a batch that
// failed there may be unread answers on the other one.
func try(rules ...statement) error {
	conn, err := nftables.New()
	if err != nil {
		return err
	}
	table := conn.AddTable(ownTable("-probe"))
	if len(rules) > 0 {
		chain := conn.AddChain(&nftables.Chain{Name: "probe", Table: table})
		for _, rule := range rules {
			conn.AddRule(&nftables.Rule{Table: table, Chain: chain, Exprs: rule})
		}
	}
	conn.DelTable(table)
	return conn.Flush()
}

func explainNFT(step string, err error) error {
	switch {
	case isOneOf(err, unix.EPERM, unix.EACCES):
		return fail(codePrivilege, "%s: %w", step, err)
	// EINVAL comes when the kernel could not load its nf_tables module.
	case isOneOf(err, unix.EPROTONOSUPPORT, unix.ENOENT, unix.EINVAL, unix.EOPNOTSUPP, unix.EAFNOSUPPORT):
		log.Printf("guard: %s: %v", step, err)
		return fail(codeUnsupported, "nftables is not available in this kernel")
	}
	return fail(codeInternal, "%s: %w", step, err)
}

func isOneOf(err error, numbers ...unix.Errno) bool {
	return slices.ContainsFunc(numbers, func(number unix.Errno) bool { return errors.Is(err, number) })
}
