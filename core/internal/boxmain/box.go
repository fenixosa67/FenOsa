// FenOsa · 2026-12-23 · GPL-3.0

// Package boxmain creates, checks and closes sing-box instances.
package boxmain

import (
	"context"
	"fmt"
	"time"

	box "github.com/sagernet/sing-box"
)

// Box is a running sing-box together with the context that its parts registered themselves in.
type Box struct {
	*box.Box
	ctx context.Context
}

// Context leads to the parts of this box: its outbounds, its router and so on.
func (b *Box) Context() context.Context { return b.ctx }

// CloseWithTimeout closes the box and tells how long that took. After limit it says that it takes long, and then goes
// on waiting only if wait is set. Otherwise the box closes in the background.
func (b *Box) CloseWithTimeout(cancel context.CancelFunc, limit time.Duration, say func(...any), wait bool) {
	begun := time.Now()
	closed := make(chan struct{})
	go func() {
		cancel()
		_ = b.Close()
		close(closed)
	}()
	report := func() {
		<-closed
		say("[Info] sing-box closed in", fmt.Sprintf("%d ms", time.Since(begun).Milliseconds()))
	}
	select {
	case <-closed:
		report()
		return
	case <-time.After(limit):
		say("[Warning] sing-box close takes longer than expected")
	}
	if wait {
		report()
	} else {
		go report()
	}
}
