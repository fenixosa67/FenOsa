// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"

	"FenOsaCore/gen"
	"FenOsaCore/internal/probe"
)

func (c *core) SpeedTest(_ context.Context, in *gen.SpeedTestRequest) (*gen.SpeedTestResponse, error) {
	if !in.GetTestDownload() && !in.GetTestUpload() && !in.GetSimpleDownload() {
		return nil, errors.New("cannot run empty test")
	}
	env, err := c.testBox(in, in.GetTestCurrent(), false)
	if errors.Is(err, errNotRunning) {
		return &gen.SpeedTestResponse{Results: []*gen.SpeedTestResult{{
			OutboundTag: new(defaultTag),
			Error:       new(err.Error()),
		}}}, nil
	}
	if err != nil {
		return nil, err
	}
	defer env.Close()
	results := probe.BatchSpeedTest(probe.TestContext(), env.Box, env.Tags, in.GetTestDownload(), in.GetTestUpload(),
		in.GetSimpleDownload(), in.GetSimpleDownloadAddr(), milliseconds(in.GetTimeoutMs()))
	answer := &gen.SpeedTestResponse{}
	for _, result := range results {
		answer.Results = append(answer.Results, describeSpeed(result))
	}
	return answer, nil
}

// QuerySpeedTest tells how far the outbound that is being tested has come.
func (c *core) QuerySpeedTest(context.Context, *gen.EmptyReq) (*gen.QuerySpeedTestResponse, error) {
	latest, running := probe.SpTQuerier.Result()
	return &gen.QuerySpeedTestResponse{Result: describeSpeed(&latest), IsRunning: &running}, nil
}

func describeSpeed(result *probe.SpeedTestResult) *gen.SpeedTestResult {
	return &gen.SpeedTestResult{
		OutboundTag:   new(result.Tag),
		DlSpeed:       new(result.DlSpeed),
		UlSpeed:       new(result.UlSpeed),
		DlBytes:       new(result.DlBytes),
		UlBytes:       new(result.UlBytes),
		Latency:       new(result.Latency),
		ServerName:    new(result.ServerName),
		ServerCountry: new(result.ServerCountry),
		Cancelled:     new(result.Cancelled),
		Error:         new(textOf(result.Error)),
	}
}
