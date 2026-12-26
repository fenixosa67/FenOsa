// FenOsa · 2026-12-23 · GPL-3.0

package main

import (
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"runtime"
	"runtime/debug"
	"syscall"
	"time"

	"FenOsaCore/internal/boxmain"
	"FenOsaCore/internal/elevation"
	"FenOsaCore/internal/guard"
	"FenOsaCore/internal/ipc"
	"FenOsaCore/internal/memory"
	"FenOsaCore/internal/parentcheck"
	"FenOsaCore/internal/rpc"
	"FenOsaCore/internal/sysdns"
)

// runCore is the program's main work and never returns. attached is set in the elevated process that a stub has
// started: that one has the window's channel already, and the window is not its parent.
func runCore(attached *elevation.Attached) {
	defer func() {
		if problem := recover(); problem != nil {
			// The window tells a crash by the exit code, and shows the first words of this.
			fmt.Fprintf(os.Stderr, "Core panicked: %v\n%s\n", problem, debug.Stack())
			os.Exit(2)
		}
	}()
	printVersions()
	fmt.Println()
	memory.SetLimit(memory.DefaultLimitMiB)
	go watchMemory()
	serveWindow(attached)
}

func serveWindow(attached *elevation.Attached) {
	channel := os.Getenv("FENOSA_CORE_SOCKET")
	if channel == "" {
		log.Fatal("FENOSA_CORE_SOCKET not set")
	}
	if attached == nil {
		parentcheck.Require()
	}
	// Before the first connection: an armed kill switch lets the core through by this group.
	if err := guard.ApplyIdentity(); err != nil {
		fmt.Fprintf(os.Stderr, "kill switch: cannot adopt the guard group: %v\n", err)
		os.Exit(guard.IdentityExitCode)
	}
	cleanUpAfterCrash()

	go endWith(parentcheck.PID(), "parent")
	if attached != nil {
		go endWith(attached.Stub, "stub")
	}
	boxmain.DisableColor()
	conn := windowChannel(channel, attached)
	fmt.Println("The core is connected to Feno.")
	rpc.Serve(conn, os.Getenv("FENOSA_CORE_DEBUG") == "1")
	sysdns.Release()
	log.Fatal("IPC connection dropped, exiting")
}

// cleanUpAfterCrash removes what an earlier core may have left in the system, and makes sure that this one does not
// leave its own DNS servers there when the system shuts down.
func cleanUpAfterCrash() {
	guard.CleanupStale()
	sysdns.RestoreStale()
	if runtime.GOOS == "darwin" {
		go releaseOnSignal()
	}
}

func windowChannel(name string, attached *elevation.Attached) net.Conn {
	if attached != nil {
		return attached.Channel
	}
	conn, err := ipc.Connect(name, parentcheck.PID())
	if err != nil {
		log.Fatal(err)
	}
	return conn
}

// releaseOnSignal is for logging out and shutting down, which end the core with a signal. macOS would keep asking a DNS
// server that is gone.
func releaseOnSignal() {
	signals := make(chan os.Signal, 1)
	signal.Notify(signals, os.Interrupt, syscall.SIGTERM, syscall.SIGHUP)
	received := <-signals
	sysdns.Release()
	log.Fatalln("received", received)
}

// aliveInterval is how often to look for the other process where the system cannot tell us that it ended.
const aliveInterval = 10 * time.Second

// endWith ends this process when the other one is gone. A core without its window would hold the Tun for ever.
func endWith(pid int, name string) {
	other, err := os.FindProcess(pid)
	if err != nil {
		log.Fatalln("find "+name+":", err)
	}
	if runtime.GOOS == "windows" {
		state, err := other.Wait()
		log.Fatalln(name+" exited:", state, err)
	}
	// Elsewhere only a parent can wait for a process. Signal 0 does nothing but ask whether it is there.
	for err == nil {
		time.Sleep(aliveInterval)
		err = other.Signal(syscall.Signal(0))
	}
	sysdns.Release()
	log.Fatalln(name+" exited:", err)
}
