// FenOsa · 2026-12-23 · GPL-3.0

package boxmain

import (
	"context"
	"os"
	"os/user"
	"strconv"

	box "github.com/sagernet/sing-box"
	"github.com/sagernet/sing-box/experimental/deprecated"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing/service"
	"github.com/sagernet/sing/service/filemanager"
)

// newContext must be called for each box anew. The parts of a box register themselves in the context, and two boxes
// with the same one would find each other's parts.
func newContext() context.Context {
	ctx := context.Background()
	if uid, gid := fileOwner(os.Getenv, lookupUser); uid > 0 && gid > 0 {
		ctx = filemanager.WithDefault(ctx, "", "", uid, gid)
	}
	ctx = service.ContextWith(ctx, deprecated.NewStderrManager(log.StdLogger()))
	return withRegistries(ctx)
}

func withRegistries(ctx context.Context) context.Context {
	return box.Context(ctx,
		include.InboundRegistry(), include.OutboundRegistry(), include.EndpointRegistry(),
		include.DNSTransportRegistry(), include.ServiceRegistry(), include.CertificateProviderRegistry())
}

// fileOwner is the user behind a core with root rights: its files shall belong to them. sudo tells who that is, and for
// a setuid core the real ids do. Windows has -1 for those.
func fileOwner(getenv func(string) string, lookup func(name string) (uid, gid int)) (uid, gid int) {
	uid, _ = strconv.Atoi(getenv("SUDO_UID"))
	gid, _ = strconv.Atoi(getenv("SUDO_GID"))
	if name := getenv("SUDO_USER"); name != "" && uid == 0 && gid == 0 {
		uid, gid = lookup(name)
	}
	if uid <= 0 || gid <= 0 {
		return os.Getuid(), os.Getgid()
	}
	return uid, gid
}

func lookupUser(name string) (uid, gid int) {
	found, err := user.Lookup(name)
	if err != nil {
		return 0, 0
	}
	uid, _ = strconv.Atoi(found.Uid)
	gid, _ = strconv.Atoi(found.Gid)
	return uid, gid
}
