// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"io"
	"log"
	"os"
	"os/exec"
	"strings"
)

// prepare fills in everything that is the same for each way of starting the program.
func prepare(command Command) *exec.Cmd {
	cmd := exec.Command(command.Path, command.Args...)
	cmd.Env = withoutOurs(os.Environ())
	cmd.Stdout, cmd.Stderr = command.output(), command.output()
	return cmd
}

func start(cmd *exec.Cmd) (child, error) {
	if err := cmd.Start(); err != nil {
		return nil, err
	}
	return execChild{cmd}, nil
}

type execChild struct{ cmd *exec.Cmd }

func (c execChild) Wait() error { return c.cmd.Wait() }
func (c execChild) Kill() error { return c.cmd.Process.Kill() }

func (c Command) output() io.Writer {
	if c.Quiet {
		return io.Discard
	}
	return &logWriter{prefix: label + ":"}
}

// logWriter logs each piece of output as it comes. It is used by its address, so that os/exec sees two different ones
// and does not mix the two streams in one entry.
type logWriter struct{ prefix string }

func (w *logWriter) Write(text []byte) (int, error) {
	log.Println(w.prefix + string(text))
	return len(text), nil
}

// withoutOurs drops FENOSA_*: these variables lead to the core's channel and its elevated copy.
func withoutOurs(environment []string) []string {
	return without(environment, func(name string) bool { return strings.HasPrefix(strings.ToUpper(name), "FENOSA_") })
}

func without(environment []string, unwanted func(name string) bool) []string {
	kept := make([]string, 0, len(environment))
	for _, entry := range environment {
		if name, _, named := strings.Cut(entry, "="); named && unwanted(name) {
			continue
		}
		kept = append(kept, entry)
	}
	return kept
}
