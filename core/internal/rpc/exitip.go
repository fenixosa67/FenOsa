// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"

	"FenOsaCore/gen"
	"FenOsaCore/internal/probe"
)

// IPTest finds out which address and country the internet sees behind each outbound. It always makes its own box.
func (c *core) IPTest(_ context.Context, in *gen.IPTestRequest) (*gen.IPTestResp, error) {
	env, err := c.testBox(in, false, false)
	if err != nil {
		return nil, err
	}
	defer env.Close()
	const cold = true
	results := probe.BatchIPTest(probe.TestContext(), env.Box, env.Tags, int(in.GetMaxConcurrency()), cold,
		milliseconds(in.GetTestTimeoutMs()), in.GetProvider())
	answer := &gen.IPTestResp{}
	for i, result := range results {
		answer.Results = append(answer.Results, describeExit(env.Tags[i], result))
	}
	return answer, nil
}

// QueryIPTest hands out the results that a running IPTest has so far, each of them once.
func (c *core) QueryIPTest(context.Context, *gen.EmptyReq) (*gen.QueryIPTestResponse, error) {
	answer := &gen.QueryIPTestResponse{}
	for _, result := range probe.IPReporter.Results() {
		answer.Results = append(answer.Results, describeExit(result.Tag, result))
	}
	return answer, nil
}

func describeExit(tag string, result *probe.IPTestResult) *gen.IPTestRes {
	return &gen.IPTestRes{
		OutboundTag: &tag,
		Ip:          &result.Result.IP,
		CountryCode: &result.Result.CountryCode,
		Error:       new(textOf(result.Error)),
	}
}
