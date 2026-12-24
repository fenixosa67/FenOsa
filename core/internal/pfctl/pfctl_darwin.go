// FenOsa · 2026-12-23 · GPL-3.0

package pfctl

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"os/exec"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	program   = "/sbin/pfctl"
	timeLimit = 5 * time.Second
)

// oneAtATime: pfctl works with several requests to the kernel, and two runs would mix theirs.
var oneAtATime sync.Mutex

// Output is what a run printed, also when it failed.
type Output struct {
	Stdout string
	Stderr string
	PID    int
}

// Run calls pfctl with a fixed PATH, because the core may run as root in an environment the user chose.
func Run(stdin []byte, args ...string) (Output, error) {
	oneAtATime.Lock()
	defer oneAtATime.Unlock()
	ctx, stop := context.WithTimeout(context.Background(), timeLimit)
	defer stop()

	var stdout, stderr bytes.Buffer
	cmd := exec.CommandContext(ctx, program, args...)
	cmd.Env = []string{"PATH=/usr/bin:/bin:/usr/sbin:/sbin"}
	cmd.Stdout, cmd.Stderr = &stdout, &stderr
	if stdin != nil {
		cmd.Stdin = bytes.NewReader(stdin)
	}
	err := cmd.Run()

	output := Output{Stdout: stdout.String(), Stderr: stderr.String()}
	if cmd.Process != nil {
		output.PID = cmd.Process.Pid
	}
	if err != nil {
		err = explain(args, output, err, ctx.Err() != nil)
	}
	return output, err
}

func explain(args []string, output Output, err error, late bool) error {
	command := "pfctl " + strings.Join(args, " ")
	if _, exited := errors.AsType[*exec.ExitError](err); late || !exited {
		return fmt.Errorf("%s: %w (%v)", command, ErrIncomplete, err)
	}
	if detail := complaint(output.Stderr); detail != "" {
		return fmt.Errorf("%s: %v: %s", command, err, detail)
	}
	return fmt.Errorf("%s: %v", command, err)
}

// Enable switches pf on with -E, which counts references; -e and -d would decide for every other user of pf too.
// Keep a reference that comes with an error: it has to be released all the same.
func Enable() (Reference, error) {
	output, err := Run(nil, "-E")
	ref := Reference{Token: tokenIn(output.Stderr + "\n" + output.Stdout)}
	if ref.Held() {
		ref.PID = strconv.Itoa(output.PID)
	} else if err == nil {
		err = errors.New("pfctl printed no reference token")
	}
	return ref, err
}

// Release gives the reference back, but only while pf still lists it as ours.
func (r Reference) Release() error {
	listed, err := Run(nil, "-s", "References")
	if err != nil {
		return err
	}
	if !holds(listed.Stdout, r) {
		return fmt.Errorf("pf reference %s of pid %s is no longer held", r.Token, r.PID)
	}
	_, err = Run(nil, "-X", r.Token)
	return err
}

// FlushAnchor empties an anchor: rules, redirects and tables.
func FlushAnchor(anchor string) error {
	_, err := Run(nil, "-a", anchor, "-F", "all")
	return err
}
