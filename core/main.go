// FenOsa · 2026-12-23 · GPL-3.0

// Command core is the part of FenOsa that runs sing-box and Xray. The window starts it and talks to it through a pipe or
// socket. The same program is also the kill switch (--guard) and answers a few questions about the computer.
package main

import (
	"fmt"
	"os"
	"runtime"

	"FenOsaCore/internal/capcheck"
	_ "FenOsaCore/internal/distro/all"
	"FenOsaCore/internal/elevation"
	"FenOsaCore/internal/guard"
	"FenOsaCore/internal/parentcheck"
	"FenOsaCore/internal/renewal"
	"FenOsaCore/internal/sysdns"

	C "github.com/sagernet/sing-box/constant"
	"github.com/xtls/xray-core/core"
)

// commands are the things that this program does instead of being the core. None of them comes back when there is more
// to report than "done".
var commands = map[string]func(arguments []string){
	"--attach":      func(arguments []string) { elevation.RunAttach(arguments, runAttached) },
	"--guard":       func([]string) { runGuard() },
	"--check":       func([]string) { check() },
	"--renew":       renew,
	"--restore-dns": func([]string) { restoreDNS() },
	"--version":     func([]string) { printVersions() },
}

func main() {
	// Nothing may be printed before a command runs: the first line on stdout can already be its answer.
	if len(os.Args) > 1 {
		if command, known := commands[os.Args[1]]; known {
			command(os.Args[2:])
			os.Exit(0)
		}
	}
	// This process then only starts the elevated one and hands it the window's channel. It prints nothing itself,
	// because its stdout belongs to the elevated one.
	if elevation.Requested() {
		parentcheck.Require()
		elevation.RunStub(elevation.ModeCore)
	}
	runCore(nil)
}

// runGuard is the kill switch. It lives in a process of its own, so that it outlasts a core that crashes.
func runGuard() {
	parentcheck.Require()
	if elevation.Requested() {
		elevation.RunStub(elevation.ModeGuard)
	}
	guard.Run(parentcheck.PID())
}

// runAttached is the elevated process that a stub has started, once it holds the window's channel.
func runAttached(attached elevation.Attached) {
	if attached.Mode == elevation.ModeGuard {
		guard.PermitExecutable(attached.Core)
		guard.Run(attached.Window, attached.Stub)
	}
	if attached.Mode == elevation.ModeRenew {
		reportRenewal(renewal.Replace(attached.Core))
		return
	}
	runCore(&attached)
}

// renew hands administrator rights on to the core of a new version. On Windows this is the new core, and the copy that
// has the rights replaces itself. Elsewhere this is the old one, and it is told where the new files are.
func renew(arguments []string) {
	parentcheck.Require()
	if elevation.Requested() {
		elevation.RunStub(elevation.ModeRenew)
		os.Exit(1)
	}
	reportRenewal(renewal.Adopt(arguments))
}

func reportRenewal(err error) {
	if err != nil {
		fmt.Fprintf(os.Stderr, "renew: %v\n", err)
		os.Exit(1)
	}
	fmt.Println("The new core has the rights of the old one.")
}

// check prints what this program may do on this computer.
func check() {
	parentcheck.Require()
	if err := capcheck.Print(os.Stdout); err != nil {
		fmt.Fprintf(os.Stderr, "check: %v\n", err)
		os.Exit(1)
	}
}

// restoreDNS gives the system its DNS servers back after a core that could not do so itself.
func restoreDNS() {
	parentcheck.Require()
	sysdns.RestoreStale()
}

func printVersions() {
	fmt.Println("sing-box:", C.Version)
	fmt.Println("Xray-core:", core.Version())
	fmt.Println("Go:", runtime.Version())
}
