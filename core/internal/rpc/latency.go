// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"
	"time"

	"FenOsaCore/gen"
	"FenOsaCore/internal/boxmain"
	"FenOsaCore/internal/netmon"
	"FenOsaCore/internal/probe"
	"FenOsaCore/internal/testenv"
)

// defaultTag is what a result is called when there was no box to name the outbounds.
const defaultTag = "proxy"

// Test measures how long a web request takes through each outbound.
func (c *core) Test(_ context.Context, in *gen.TestReq) (*gen.TestResp, error) {
	live := in.GetTestCurrent()
	// A subscription can have dozens of configs, each with a balancer that asks all its servers over and over. All of them
	// together would hold up the line, and with it the very requests that are measured.
	env, err := c.testBox(in, live, true)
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
	// The first request can measure the handshakes as well: a box made for the test has no connections yet, and most protocols open one for
	// each request in the running box too. Asked twice, both give figures that can be compared.
	const warmUp = true
	test := func(tags []string) []*probe.URLTestResult {
		return probe.BatchURLTest(ctx, env.Box, tags, in.GetUrl(), int(in.GetMaxConcurrency()), warmUp, milliseconds(in.GetTestTimeoutMs()))
	}
	results := test(env.Tags)
	if !live {
		testSilentAgain(ctx, env, results, outage, test)
	}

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

// testSilentAgain gives the servers with a balancer a second chance, now with its observatory, and puts the new results in the place of the
// old ones.
func testSilentAgain(ctx context.Context, env *testenv.Env[*boxmain.Box], results []*probe.URLTestResult, outage *probe.Outage,
	test func(tags []string) []*probe.URLTestResult) {
	places := make(map[string]int)
	var silent []string
	for i, result := range results {
		if result.Error != nil && !errors.Is(result.Error, probe.ErrTestAborted) && !blameNetwork(result, outage) {
			places[env.Tags[i]] = i
			silent = append(silent, env.Tags[i])
		}
	}
	if len(silent) == 0 || ctx.Err() != nil {
		return
	}
	for _, result := range test(env.Observe(ctx, silent)) {
		if result.Error == nil {
			results[places[result.Tag]] = result
		}
	}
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
	took := result.Duration
	if result.Error == nil {
		took = max(took, time.Millisecond) // 0 stands for no answer, and a server at home can be quicker than that
	}
	return &gen.URLTestResp{
		OutboundTag: &tag,
		LatencyMs:   inMilliseconds(took),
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
