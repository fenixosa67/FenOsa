// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"time"

	"FenOsaCore/gen"
)

// Small conversions between Go values and the fields of the messages. A field that is a pointer can be left out. The
// window reads one that is missing as empty, but each answer keeps to setting the fields it has always set.

// textOf is the text of an error, and empty without one.
func textOf(err error) string {
	if err == nil {
		return ""
	}
	return err.Error()
}

// unlessEmpty leaves the field out when there is nothing to say.
func unlessEmpty(text string) *string {
	if text == "" {
		return nil
	}
	return &text
}

// failure is an ErrorResp that has its field only when something went wrong.
func failure(err error) *gen.ErrorResp { return &gen.ErrorResp{Error: unlessEmpty(textOf(err))} }

// outcome is an ErrorResp that always has its field.
func outcome(err error) *gen.ErrorResp { return &gen.ErrorResp{Error: new(textOf(err))} }

func count(n int) *int32 { return new(int32(n)) }

func milliseconds(n int32) time.Duration { return time.Duration(n) * time.Millisecond }

// inMilliseconds is how a measured time is sent.
func inMilliseconds(d time.Duration) *int32 { return new(int32(d.Milliseconds())) }

// moment is how a point in time is sent; 0 stands for never.
func moment(t time.Time) *int64 {
	if t.IsZero() {
		return new(int64(0))
	}
	return new(t.UnixMilli())
}
