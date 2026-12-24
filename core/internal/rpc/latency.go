// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"

	"FenOsaCore/gen"
	"FenOsaCore/internal/netmon"
	"FenOsaCore/internal/probe"
)

// defaultTag is what a result is called when there was no box to name the outbounds.
const defaultTag = "proxy"

// Test measures how long a web request takes through each outbound.
func (c *core) Test(_ context.Context, in *gen.TestReq) (*gen.TestResp, error) {
	live := in.GetTestCurrent()
	env, err := c.testBox(in, live)
	if errors.Is(err, errNotRunning) {
		return &gen.TestResp{Results: []*gen.URLTestResp{{
			OutboundTag: new(defaultTag),
			LatencyMs:   count(0),
			Error:       new(err.Error()),
		}}}, nil
	}
	if err != nil {
		return nil, err
	}
	defer env.Close()

	// Asked for only once: after StopTest it would be a fresh one that nobody has cancelled.
	ctx := testContext(live)
	outage, stopWatching := probe.WatchOutage(netmon.Monitor())
	defer stopWatching()
	// A box made for the test has no connections yet, so its first request would measure the handshakes as well.
	warmUp := !live
	results := probe.BatchURLTest(ctx, env.Box, env.Tags, in.GetUrl(), int(in.GetMaxConcurrency()), warmUp,
		milliseconds(in.GetTestTimeoutMs()))

	answer := &gen.TestResp{}
	failed := make(map[string]bool)
	for i, result := range results {
		described := describeLatency(env.Tags[i], result)
		if blameNetwork(result, outage) {
			described.Inconclusive = new(true)
		}
		failed[env.Tags[i]] = described.GetError() != ""
		answer.Results = append(answer.Results, described)
	}
	answer.VpnStatus = tunnelsOfFailed(ctx, env.Box, in.GetVpnEndpointTags(), failed)
	return answer, nil
}

// testContext ends with StopTest. Tests on the running box are marked, because that box can already resolve names.
func testContext(live bool) context.Context {
	if live {
		return probe.LiveInstance(probe.TestContext())
	}
	return probe.TestContext()
}

// blameNetwork tells whether a test failed while the computer itself had no network. A test that was stopped did not
// fail because of that.
func blameNetwork(result *probe.URLTestResult, outage *probe.Outage) bool {
	if textOf(result.Error) == "" || errors.Is(result.Error, probe.ErrTestAborted) || errors.Is(result.Error, context.Canceled) {
		return false
	}
	return outage.Overlaps(result.Started, result.Finished)
}

func describeLatency(tag string, result *probe.URLTestResult) *gen.URLTestResp {
	return &gen.URLTestResp{
		OutboundTag: &tag,
		LatencyMs:   inMilliseconds(result.Duration),
		Error:       new(textOf(result.Error)),
	}
}

// StopTest ends every test that is running.
func (c *core) StopTest(context.Context, *gen.EmptyReq) (*gen.EmptyResp, error) {
	probe.CancelTests()
	return &gen.EmptyResp{}, nil
}

// QueryURLTest hands out the results that a running Test has so far, each of them once.
func (c *core) QueryURLTest(context.Context, *gen.EmptyReq) (*gen.QueryURLTestResponse, error) {
	answer := &gen.QueryURLTestResponse{}
	for _, result := range probe.URLReporter.Results() {
		answer.Results = append(answer.Results, describeLatency(result.Tag, result))
	}
	return answer, nil
}
