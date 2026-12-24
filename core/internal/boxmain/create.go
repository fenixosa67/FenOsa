// FenOsa · 2026-12-23 · GPL-3.0

package boxmain

import (
	"context"
	"os"
	"os/signal"
	"syscall"
	"time"

	box "github.com/sagernet/sing-box"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
)

// Create builds a box from its JSON configuration and starts it. The adjust functions may change the options before.
// onCreated is called between building and starting: the Xray instances that belong to a box have to be up when it
// starts, and they resolve names through it.
func Create(content []byte, onCreated func(context.Context), adjust ...func(*option.Options)) (*Box, context.CancelFunc, error) {
	ctx := newContext()
	options, err := readOptions(ctx, content)
	if err != nil {
		return nil, nil, err
	}
	if plainLog {
		withoutColor(options)
	}
	for _, change := range adjust {
		change(options)
	}
	ctx, cancel := context.WithCancel(ctx)
	instance, err := box.New(box.Options{Context: ctx, Options: *options})
	if err != nil {
		cancel()
		return nil, nil, E.Cause(err, "create service")
	}
	if onCreated != nil {
		onCreated(ctx)
	}
	if err = start(instance, cancel); err != nil {
		cancel()
		return nil, nil, E.Cause(err, "start service")
	}
	return &Box{Box: instance, ctx: ctx}, cancel, nil
}

// start can take long, for instance while a rule set is loaded, and it does not look at signals. So a signal cancels
// the box, and a box that ignores even that takes the whole program down.
func start(instance *box.Box, cancel context.CancelFunc) error {
	signals := make(chan os.Signal, 1)
	signal.Notify(signals, os.Interrupt, syscall.SIGTERM, syscall.SIGHUP)
	defer signal.Stop(signals)
	started := make(chan struct{})
	defer close(started)
	go func() {
		select {
		case <-started:
			return
		case <-signals:
			cancel()
		}
		select {
		case <-started:
		case <-time.After(C.FatalStopTimeout):
			log.Fatal("sing-box did not close!")
		}
	}()
	return instance.Start()
}

// Check builds a box and throws it away. It opens nothing.
func Check(content []byte) error {
	ctx, cancel := context.WithCancel(withRegistries(context.Background()))
	defer cancel()
	options, err := readOptions(ctx, content)
	if err != nil {
		return err
	}
	instance, err := box.New(box.Options{Context: ctx, Options: *options})
	if err != nil {
		return err
	}
	_ = instance.Close()
	return nil
}
