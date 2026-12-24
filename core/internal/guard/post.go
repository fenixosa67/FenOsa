// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"log"
	"runtime/debug"
	"sync"
	"time"

	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/logger"
)

const roundTime = 5 * time.Second

// duty is work that a standing wall needs again and again.
type duty struct {
	// onChange also calls for it right after the network interfaces changed.
	onChange bool
	// do returns an error when the wall no longer holds, and a warning when the user should know something.
	do func() (warning string, err error)
}

// event is either a warning or the end of the wall.
type event struct {
	warning string
	fatal   error
}

// post is a wall together with those who look after it.
type post struct {
	wall   wall
	events chan event
	stop   chan struct{}
	once   sync.Once
	busy   sync.WaitGroup
}

func newPost(wall wall) *post {
	return &post{wall: wall, events: make(chan event, 16), stop: make(chan struct{})}
}

func (p *post) man(settings *settings) error {
	warnings, err := p.wall.raise(settings)
	if err != nil {
		return err
	}
	for _, warning := range warnings {
		p.warn(warning)
	}
	for _, duty := range p.wall.duties() {
		p.busy.Add(1)
		go p.perform(duty)
	}
	return nil
}

// leave takes the wall down after its duties have ended: they use the same connection to the system.
func (p *post) leave() {
	p.once.Do(func() { close(p.stop) })
	p.busy.Wait()
	p.wall.lower()
}

func (p *post) perform(duty duty) {
	defer p.busy.Done()
	// A panic here must not end the process with the rules still up. It goes to the main loop, which takes them down.
	defer func() {
		if r := recover(); r != nil {
			log.Printf("guard: panic: %v\n%s", r, debug.Stack())
			p.end(fail(codeInternal, "internal error: %v", r))
		}
	}()
	var changes <-chan struct{}
	if duty.onChange {
		seen, done := networkChanges()
		defer done()
		changes = seen
	}
	rounds := time.NewTicker(roundTime)
	defer rounds.Stop()
	for {
		select {
		case <-p.stop:
			return
		case <-changes:
		case <-rounds.C:
		}
		warning, err := duty.do()
		if err != nil {
			p.end(err)
			return
		}
		if warning != "" {
			p.warn(warning)
		}
	}
}

// warn rather loses a warning than waits.
func (p *post) warn(text string) {
	select {
	case p.events <- event{warning: text}:
	default:
	}
}

func (p *post) end(err error) {
	select {
	case p.events <- event{fatal: err}:
	case <-p.stop:
	}
}

// networkChanges tells of changed interfaces and routes. Several changes at once may come as one. Where that does not
// work, the regular rounds have to do.
func networkChanges() (changes <-chan struct{}, done func()) {
	changed := make(chan struct{}, 1)
	monitor, err := tun.NewNetworkUpdateMonitor(logger.NOP())
	if err == nil {
		monitor.RegisterCallback(func() {
			select {
			case changed <- struct{}{}:
			default:
			}
		})
		err = monitor.Start()
	}
	if err != nil {
		log.Printf("guard: network monitor unavailable, polling only: %v", err)
		return changed, func() {}
	}
	return changed, func() { _ = monitor.Close() }
}
