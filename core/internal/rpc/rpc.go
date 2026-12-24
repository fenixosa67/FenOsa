// FenOsa · 2026-12-23 · GPL-3.0

// Package rpc answers the window's questions: it starts and stops the box and tells what happens in it.
package rpc

import (
	"log"
	"net"
	"runtime/debug"
	"sync"
	"sync/atomic"
	"time"

	"FenOsaCore/internal/process"
	"FenOsaCore/internal/xray"
)

// core is what the answers are made from. The window sends its questions without waiting for the answers, so any two of
// them can run at the same time.
type core struct {
	debug bool

	// Each of these is put in place as a whole, so nobody has to wait for a start that takes long.
	box  atomic.Pointer[session]    // nil while nothing runs
	xray atomic.Pointer[xray.Stack] // in place before its instances start, so each one can be found as soon as it is up

	redirectMark atomic.Uint32 // see mark.go
	lastClosed   atomic.Uint64 // see closed.go

	lifecycle    sync.Mutex // one Start or Stop at a time; it also guards the two below
	extra        *process.Process
	stopWatching func()
}

func newCore(debug bool) *core {
	c := &core{debug: debug}
	// The window keeps its last number when the core is replaced. Numbers taken from the clock are always beyond it.
	c.lastClosed.Store(uint64(time.Now().UnixNano()))
	return c
}

// Serve answers questions until the window is gone, and closes the channel. What becomes of the core then is up to the
// caller. With debug the configurations are written to the log.
func Serve(conn net.Conn, debug bool) {
	defer conn.Close()
	c := newCore(debug)
	c.followNetwork()
	c.serve(conn)
}

func (c *core) serve(conn net.Conn) {
	methods := c.methods()
	replies := replies{to: conn}
	questions := newQuestions(conn)
	for {
		asked, err := questions.next()
		if err != nil {
			return
		}
		go func() { replies.send(asked.number, methods.answer(asked)) }()
	}
}

// answer never panics: main only catches panics of its own goroutine, and one bad question must not end the core.
func (m methodTable) answer(asked question) (result reply) {
	defer func() {
		if problem := recover(); problem != nil {
			log.Printf("panic in %s: %v\n%s", asked.method, problem, debug.Stack())
			result = refusef("core panic in %s: %v", asked.method, problem)
		}
	}()
	method, known := m[asked.method]
	if !known {
		return refusef("unknown method: %s", asked.method)
	}
	data, err := method(asked.data)
	if err != nil {
		return refusef("%s", err.Error())
	}
	return reply{data: data}
}
