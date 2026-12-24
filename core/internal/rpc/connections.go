// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"
	"os"
	"slices"
	"strings"
	"time"

	"FenOsaCore/gen"

	"github.com/gofrs/uuid/v5"
	"github.com/sagernet/sing-box/common/trafficcontrol"
)

var errNoTraffic = errors.New("no traffic manager found")

// QueryStats gives the bytes that passed each outbound since the last time it was asked.
func (c *core) QueryStats(context.Context, *gen.EmptyReq) (*gen.QueryStatsResp, error) {
	answer := &gen.QueryStatsResp{Ups: make(map[string]int64), Downs: make(map[string]int64)}
	running := c.box.Load()
	if running == nil {
		return answer, nil
	}
	traffic := running.traffic()
	if traffic == nil {
		return answer, nil
	}
	tags, err := running.tags()
	if err != nil {
		return nil, err
	}
	for _, tag := range tags {
		answer.Ups[tag], answer.Downs[tag] = traffic.TotalOutbound(tag)
	}
	return answer, nil
}

// QueryConnections takes nothing out of the list of closed connections: the same question gets them again for as long
// as the core keeps them.
func (c *core) QueryConnections(_ context.Context, in *gen.QueryConnectionsReq) (*gen.QueryConnectionsResp, error) {
	running := c.box.Load()
	if running == nil {
		return &gen.QueryConnectionsResp{ClosedSeq: new(c.lastClosed.Load())}, nil
	}
	traffic := running.traffic()
	if traffic == nil {
		return nil, errNoTraffic
	}
	// The closed ones first. The box takes a connection off its list before it reports the end, so one that closes
	// just now is in neither answer and comes with the next one. The other way round it could be in both.
	closed, last := running.closed.since(in.GetClosedAfter(), time.Now())
	active := traffic.Connections()
	items := running.matchedItems(slices.Concat(closed, active))
	return &gen.QueryConnectionsResp{
		Active:    describeAll(active, items),
		Closed:    describeAll(closed, items),
		ClosedSeq: &last,
	}, nil
}

func describeAll(connections []*trafficcontrol.TrackerMetadata, items map[uuid.UUID]string) []*gen.ConnectionMetaData {
	described := make([]*gen.ConnectionMetaData, 0, len(connections))
	for _, connection := range connections {
		described = append(described, describe(connection, items[connection.ID]))
	}
	return described
}

func describe(connection *trafficcontrol.TrackerMetadata, item string) *gen.ConnectionMetaData {
	about := &connection.Metadata
	var program, source, rule string
	if owner := about.ProcessInfo; owner != nil && len(owner.ProcessPaths) > 0 {
		program = owner.ProcessPaths[0]
	}
	if about.Source.IsValid() {
		source = about.Source.String()
	}
	if connection.Rule != nil {
		rule = connection.Rule.String()
	}
	return &gen.ConnectionMetaData{
		Id:          new(connection.ID.String()),
		CreatedAt:   new(connection.CreatedAt.UnixMilli()),
		ClosedAt:    moment(connection.ClosedAt),
		Upload:      new(connection.Upload.Load()),
		Download:    new(connection.Download.Load()),
		Outbound:    new(connection.Outbound),
		Chain:       connection.Chain,
		Network:     new(about.Network),
		Source:      &source,
		Dest:        new(about.Destination.String()),
		Protocol:    new(about.Protocol),
		Domain:      new(about.Domain),
		Process:     new(program[strings.LastIndexByte(program, os.PathSeparator)+1:]),
		ProcessPath: &program,
		Rule:        &rule,
		RuleItem:    &item,
	}
}

// CloseConnections passes over connections that are gone already: the list on the screen is always a little old.
func (c *core) CloseConnections(_ context.Context, in *gen.CloseConnectionsRequest) (*gen.CloseConnectionsResponse, error) {
	if len(in.GetIds()) == 0 {
		return &gen.CloseConnectionsResponse{Closed: count(0)}, nil
	}
	running := c.box.Load()
	if running == nil {
		return &gen.CloseConnectionsResponse{Error: new(errNoInstance.Error())}, nil
	}
	traffic := running.traffic()
	if traffic == nil {
		return &gen.CloseConnectionsResponse{Error: new(errNoTraffic.Error())}, nil
	}
	closed := 0
	for _, text := range in.GetIds() {
		id, err := uuid.FromString(text)
		if err != nil {
			continue
		}
		if connection := traffic.Connection(id); connection != nil {
			_ = connection.Close()
			closed++
		}
	}
	return &gen.CloseConnectionsResponse{Closed: count(closed)}, nil
}
