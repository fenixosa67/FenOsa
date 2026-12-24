// FenOsa · 2026-12-23 · GPL-3.0

package elevation

import (
	"bufio"
	"fmt"
	"io"
	"time"
)

// maxLine leaves room for a request with a long environment.
const maxLine = 1 << 20

// lateError says how long nothing came.
type lateError time.Duration

func (e lateError) Error() string { return fmt.Sprintf("nothing received within %v", time.Duration(e)) }

// lines reads the other side's words one line at a time. After a lateError it must not be used again, because that read
// is still going on.
type lines struct{ scanner *bufio.Scanner }

func newLines(source io.Reader) lines {
	scanner := bufio.NewScanner(source)
	scanner.Buffer(make([]byte, 0, 4096), maxLine)
	return lines{scanner}
}

// next waits as long as limit says, or for ever when it is 0. The end of the input is io.EOF.
func (l lines) next(limit time.Duration) (string, error) {
	done := make(chan bool, 1)
	go func() { done <- l.scanner.Scan() }()
	var late <-chan time.Time
	if limit > 0 {
		late = time.After(limit)
	}
	select {
	case more := <-done:
		if more {
			return l.scanner.Text(), nil
		}
		if err := l.scanner.Err(); err != nil {
			return "", err
		}
		return "", io.EOF
	case <-late:
		return "", lateError(limit)
	}
}
