// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"

	"google.golang.org/protobuf/proto"
)

type method func(data []byte) ([]byte, error)

type methodTable map[string]method

// methods lists what the window can ask for, by the names of the service in libcore.proto.
func (c *core) methods() methodTable {
	return methodTable{
		"Start":       asMethod(c.Start),
		"Stop":        asMethod(c.Stop),
		"CheckConfig": asMethod(c.CheckConfig),

		"QueryStats":         asMethod(c.QueryStats),
		"QueryConnections":   asMethod(c.QueryConnections),
		"CloseConnections":   asMethod(c.CloseConnections),
		"QueryAutoSelectors": asMethod(c.QueryAutoSelectors),
		"QueryVPNStatus":     asMethod(c.QueryVPNStatus),
		"SubmitVPNChallenge": asMethod(c.SubmitVPNChallenge),
		"CancelVPNChallenge": asMethod(c.CancelVPNChallenge),
		"UpdateRuleSets":     asMethod(c.UpdateRuleSets),

		"Test":           asMethod(c.Test),
		"StopTest":       asMethod(c.StopTest),
		"QueryURLTest":   asMethod(c.QueryURLTest),
		"IPTest":         asMethod(c.IPTest),
		"QueryIPTest":    asMethod(c.QueryIPTest),
		"SpeedTest":      asMethod(c.SpeedTest),
		"QuerySpeedTest": asMethod(c.QuerySpeedTest),

		"IsPrivileged":        asMethod(c.IsPrivileged),
		"GetDefaultInterface": asMethod(c.GetDefaultInterface),
		"ListProcesses":       asMethod(c.ListProcesses),
		"WarpRegister":        asMethod(c.WarpRegister),
		"GenQuicSignature":    asMethod(c.GenQuicSignature),
	}
}

// messagePointer says that *Q, and not Q itself, is the message.
type messagePointer[Q any] interface {
	*Q
	proto.Message
}

// asMethod wraps the decoding of the question and the encoding of the answer around a handler. An error of the handler
// refuses the question; what the window shows in its own way travels inside the answer instead.
func asMethod[Q any, P messagePointer[Q], A proto.Message](handler func(context.Context, P) (A, error)) method {
	return func(data []byte) ([]byte, error) {
		asked := P(new(Q))
		if err := proto.Unmarshal(data, asked); err != nil {
			return nil, err
		}
		answer, err := handler(context.Background(), asked)
		if err != nil {
			return nil, err
		}
		return proto.Marshal(answer)
	}
}
