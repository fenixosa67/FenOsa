// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"bufio"
	"encoding/binary"
	"fmt"
	"io"
	"sync"
)

// On the channel, with all numbers little-endian:
//
//	question: number uint32, method length uint16, method, data length uint32, data
//	reply:    number uint32, refused uint8, data length uint32, data
//
// Replies come in any order; the number tells which question one belongs to.

type question struct {
	number uint32
	method string
	data   []byte
}

type questions struct{ from *bufio.Reader }

func newQuestions(from io.Reader) questions { return questions{bufio.NewReader(from)} }

func (q questions) next() (question, error) {
	var asked question
	var methodLength uint16
	if err := q.numbers(&asked.number, &methodLength); err != nil {
		return question{}, err
	}
	method, err := q.bytes(int64(methodLength))
	if err != nil {
		return question{}, err
	}
	var dataLength uint32
	if err = q.numbers(&dataLength); err != nil {
		return question{}, err
	}
	asked.method = string(method)
	asked.data, err = q.bytes(int64(dataLength))
	return asked, err
}

func (q questions) numbers(targets ...any) error {
	for _, target := range targets {
		if err := binary.Read(q.from, binary.LittleEndian, target); err != nil {
			return err
		}
	}
	return nil
}

func (q questions) bytes(length int64) ([]byte, error) {
	content := make([]byte, length)
	_, err := io.ReadFull(q.from, content)
	return content, err
}

type reply struct {
	refused bool
	data    []byte // when refused, the reason in plain text
}

func refusef(format string, values ...any) reply {
	return reply{refused: true, data: fmt.Appendf(nil, format, values...)}
}

// frame puts a reply into one piece, so that it reaches the window whole or not at all.
func (r reply) frame(number uint32) []byte {
	frame := make([]byte, 0, 9+len(r.data))
	frame = binary.LittleEndian.AppendUint32(frame, number)
	if r.refused {
		frame = append(frame, 1)
	} else {
		frame = append(frame, 0)
	}
	frame = binary.LittleEndian.AppendUint32(frame, uint32(len(r.data)))
	return append(frame, r.data...)
}

type replies struct {
	mutex sync.Mutex
	to    io.Writer
}

// send does not tell about a lost channel. The reader notices it too, and that ends the core.
func (r *replies) send(number uint32, answer reply) {
	frame := answer.frame(number)
	r.mutex.Lock()
	defer r.mutex.Unlock()
	_, _ = r.to.Write(frame)
}
