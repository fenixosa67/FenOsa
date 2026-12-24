// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"testing"

	"FenOsaCore/gen"

	"google.golang.org/protobuf/proto"
	"google.golang.org/protobuf/reflect/protoreflect"
	"google.golang.org/protobuf/types/dynamicpb"
)

// The core does not use the generated server, so nothing but this test notices a method that is missing.
func TestMethodsAreThoseOfTheService(t *testing.T) {
	table := newCore(false).methods()
	service := gen.File_libcore_proto.Services().ByName("LibcoreService")
	methods := service.Methods()
	for i := range methods.Len() {
		if name := string(methods.Get(i).Name()); table[name] == nil {
			t.Errorf("%s is not answered", name)
		}
	}
	if len(table) != methods.Len() {
		t.Errorf("%d methods, the service has %d", len(table), methods.Len())
	}
}

// These need neither a box nor the network, and must answer with the message that the service names.
func TestHarmlessAnswersHaveTheRightType(t *testing.T) {
	table := newCore(false).methods()
	methods := gen.File_libcore_proto.Services().ByName("LibcoreService").Methods()
	for _, name := range []string{
		"Stop", "QueryStats", "QueryConnections", "CloseConnections", "QueryAutoSelectors",
		"QueryVPNStatus", "UpdateRuleSets", "QueryURLTest", "QueryIPTest", "QuerySpeedTest",
		"IsPrivileged",
	} {
		data, err := table[name](nil)
		if err != nil {
			t.Errorf("%s: %v", name, err)
			continue
		}
		answer := dynamicpb.NewMessage(methods.ByName(protoreflect.Name(name)).Output())
		if err = proto.Unmarshal(data, answer); err != nil {
			t.Errorf("%s: %v", name, err)
		}
		if unknown := answer.GetUnknown(); len(unknown) > 0 {
			t.Errorf("%s: the answer has fields that its message does not know", name)
		}
	}
}

func TestWithoutABox(t *testing.T) {
	c := newCore(false)
	stats, err := c.QueryStats(nil, nil)
	if err != nil || len(stats.Ups) != 0 {
		t.Errorf("QueryStats: %v, %v", stats, err)
	}
	connections, err := c.QueryConnections(nil, &gen.QueryConnectionsReq{})
	if err != nil || connections.GetClosedSeq() == 0 {
		t.Errorf("QueryConnections: %v, %v", connections, err)
	}
	closed, err := c.CloseConnections(nil, &gen.CloseConnectionsRequest{Ids: []string{"x"}})
	if err != nil || closed.GetError() != "no instance is running" {
		t.Errorf("CloseConnections: %v, %v", closed, err)
	}
	tunnels, err := c.QueryVPNStatus(nil, &gen.VPNStatusRequest{EndpointTags: []string{"a", "b"}})
	if err != nil || len(tunnels.Results) != 2 || tunnels.Results[1].GetTag() != "b" ||
		tunnels.Results[1].GetError() != "Instance is not running" || tunnels.Results[1].Connected == nil {
		t.Errorf("QueryVPNStatus: %v, %v", tunnels, err)
	}
	tested, err := c.Test(nil, &gen.TestReq{TestCurrent: new(true)})
	if err != nil || len(tested.Results) != 1 || tested.Results[0].GetOutboundTag() != "proxy" ||
		tested.Results[0].GetError() != "Instance is not running" {
		t.Errorf("Test: %v, %v", tested, err)
	}
	if _, err = c.SpeedTest(nil, &gen.SpeedTestRequest{}); err == nil || err.Error() != "cannot run empty test" {
		t.Errorf("SpeedTest: %v", err)
	}
}
