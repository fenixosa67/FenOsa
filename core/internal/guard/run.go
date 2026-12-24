// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"bufio"
	"fmt"
	"io"
	"log"
	"os"
	"os/signal"
	"runtime"
	"runtime/debug"
	"strings"
	"syscall"
	"time"
)

const (
	settingsWait = 10 * time.Second
	processWait  = time.Second
)

// Exit codes of the guard.
const (
	exitDone     = 0
	exitNotReady = 1
	exitPanic    = 2
	exitLost     = 3
)

// Run is the whole life of a guard process and does not return. On standard output it writes one line for each thing
// the window has to know: READY, WARN <text>, ERROR <code> <text> when it cannot begin and FAIL <code> <text> when the
// rules are gone. It ends with its parent, or with any of the other processes.
func Run(parent int, others ...int) {
	signal.Ignore(syscall.SIGPIPE)
	log.SetOutput(os.Stderr)
	// Asked for before anything is blocked: a signal in the middle of that would leave pf's rules behind on macOS.
	signals := make(chan os.Signal, 1)
	signal.Notify(signals, os.Interrupt, syscall.SIGTERM, syscall.SIGHUP)
	life := life{
		input:   os.Stdin,
		output:  os.Stdout,
		build:   newWall,
		signals: signals,
		wait:    settingsWait,
		watch:   func(ended chan<- string) { watchProcesses(parent, others, ended) },
	}
	os.Exit(life.run())
}

// life is a guard with everything that it touches, for the tests to put something else there.
type life struct {
	input   io.Reader
	output  io.Writer
	build   func() (wall, error)
	signals <-chan os.Signal
	wait    time.Duration
	// watch reports why the guard is no longer needed.
	watch func(ended chan<- string)
}

func (l *life) run() (exitCode int) {
	var p *post
	defer func() {
		if r := recover(); r != nil {
			stack := debug.Stack()
			if p != nil {
				p.leave()
			}
			fmt.Fprintf(os.Stderr, "guard panicked: %v\n%s\n", r, stack)
			exitCode = exitPanic
		}
	}()

	input := bufio.NewReader(l.input)
	settings, err := receiveSettings(input, l.wait)
	if err != nil {
		return l.notReady(err)
	}
	built, err := l.build()
	if err != nil {
		return l.notReady(err)
	}
	p = newPost(built)
	if err = p.man(settings); err != nil {
		p.leave()
		return l.notReady(err)
	}
	l.say("READY")

	ended := make(chan string, 1)
	go func() {
		_, _ = io.Copy(io.Discard, input)
		ended <- "stdin closed"
	}()
	l.watch(ended)
	return l.stand(p, ended)
}

func (l *life) notReady(err error) int {
	l.say("ERROR", codeOf(err), err.Error())
	return exitNotReady
}

func (l *life) stand(p *post, ended <-chan string) int {
	for {
		select {
		case reason := <-ended:
			log.Printf("guard: %s, disarming", reason)
			p.leave()
			return exitDone
		case received := <-l.signals:
			log.Printf("guard: %v, disarming", received)
			p.leave()
			return exitDone
		case event := <-p.events:
			if event.fatal == nil {
				l.say("WARN", event.warning)
				continue
			}
			// First the word, then the clean-up: that can take a while, and the user is without protection now.
			l.say("FAIL", codeOf(event.fatal), event.fatal.Error())
			p.leave()
			return exitLost
		}
	}
}

var oneLine = strings.NewReplacer("\r", " ", "\n", " ")

func (l *life) say(words ...string) {
	_, _ = fmt.Fprintln(l.output, oneLine.Replace(strings.Join(words, " ")))
}

func receiveSettings(input *bufio.Reader, wait time.Duration) (*settings, error) {
	type result struct {
		line string
		err  error
	}
	received := make(chan result, 1)
	go func() {
		line, err := input.ReadString('\n')
		received <- result{line, err}
	}()
	select {
	case got := <-received:
		if got.err != nil && strings.TrimSpace(got.line) == "" {
			return nil, fail(codeConfig, "no configuration received: %v", got.err)
		}
		return readSettings(got.line)
	case <-time.After(wait):
		return nil, fail(codeConfig, "no configuration received within %v", wait)
	}
}

// watchProcesses: the end of the standard input alone is not enough. When the window dies, a process that it started
// may still hold the other end.
func watchProcesses(parent int, others []int, ended chan<- string) {
	watch := func(pid int, wait func() string) {
		if pid > 1 {
			go func() { ended <- wait() }()
		}
	}
	watch(parent, func() string { return waitForParent(parent) })
	for _, pid := range others {
		watch(pid, func() string { return waitForProcess(pid, fmt.Sprintf("process %d", pid)) })
	}
}

// waitForParent: on Unix a process whose parent died gets a new one.
func waitForParent(pid int) string {
	if runtime.GOOS == "windows" {
		return waitForProcess(pid, "parent")
	}
	for os.Getppid() == pid {
		time.Sleep(processWait)
	}
	return "parent exited"
}

func waitForProcess(pid int, name string) string {
	process, err := os.FindProcess(pid)
	if err != nil {
		return name + " not found"
	}
	if runtime.GOOS == "windows" {
		_, _ = process.Wait()
	} else {
		for process.Signal(syscall.Signal(0)) == nil {
			time.Sleep(processWait)
		}
	}
	return name + " exited"
}
