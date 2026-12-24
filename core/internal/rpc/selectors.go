// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"

	"FenOsaCore/gen"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/protocol/group"
	"github.com/sagernet/sing/service"
)

// autoSelectors are the groups of the running box that choose their server by themselves.
func (c *core) autoSelectors() []group.AutoSelectorGroup {
	running := c.box.Load()
	if running == nil {
		return nil
	}
	outbounds := service.FromContext[adapter.OutboundManager](running.Context())
	if outbounds == nil {
		return nil
	}
	var selectors []group.AutoSelectorGroup
	for _, outbound := range outbounds.Outbounds() {
		if selector, chooses := outbound.(group.AutoSelectorGroup); chooses {
			selectors = append(selectors, selector)
		}
	}
	return selectors
}

func (c *core) QueryAutoSelectors(context.Context, *gen.EmptyReq) (*gen.QueryAutoSelectorsResponse, error) {
	answer := &gen.QueryAutoSelectorsResponse{}
	for _, selector := range c.autoSelectors() {
		answer.Groups = append(answer.Groups, describeSelector(selector.Status()))
	}
	return answer, nil
}

func describeSelector(status group.AutoSelectorStatus) *gen.AutoSelectorStatus {
	described := &gen.AutoSelectorStatus{
		Tag:   &status.Tag,
		Phase: &status.Phase,

		Selected:         &status.Selected,
		SelectedUdp:      &status.SelectedUDP,
		Pinned:           &status.Pinned,
		LastSwitchMs:     moment(status.LastSwitchAt),
		LastSwitchReason: &status.LastSwitchReason,

		Strategy:        &status.Strategy,
		FailbackChecks:  count(status.FailbackChecks),
		FailbackDelayMs: new(status.FailbackDelay.Milliseconds()),
		Passive:         &status.Passive,
		SitesRemembered: count(status.SitesRemembered),
		Balance:         &status.Balance,
		BalanceMode:     &status.BalanceMode,

		Suspended:        &status.Suspended,
		SuspendedSinceMs: moment(status.SuspendedSince),
		ProbesInFlight:   count(status.ProbesInFlight),
		RoundsCompleted:  count(status.RoundsCompleted),
		LastRoundMs:      moment(status.LastRoundAt),
		NextRoundMs:      moment(status.NextRoundAt),

		MembersTotal:     count(status.MembersTotal),
		MembersProbed:    count(status.MembersProbed),
		MembersAlive:     count(status.MembersAlive),
		MembersQualified: count(status.MembersQualified),
		MembersCooldown:  count(status.MembersCooldown),
	}
	for _, member := range status.Members {
		described.Members = append(described.Members, describeMember(member))
	}
	return described
}

func describeMember(member group.AutoSelectorMemberStatus) *gen.AutoSelectorMember {
	return &gen.AutoSelectorMember{
		Tag:         &member.Tag,
		Rank:        count(member.Rank),
		Priority:    count(member.Priority),
		State:       &member.State,
		Selected:    &member.Selected,
		SelectedUdp: &member.SelectedUDP,
		Qualified:   &member.Qualified,
		Active:      &member.Active,

		AverageMs:   count(member.AverageMs),
		DeviationMs: count(member.DeviationMs),
		MinMs:       count(member.MinMs),
		MaxMs:       count(member.MaxMs),
		FirstByteMs: count(member.FirstByteMs),
		Samples:     count(member.Samples),

		Probes:          count(member.Probes),
		Failures:        count(member.Failures),
		Streak:          count(member.Streak),
		DialTotal:       count(member.DialTotal),
		DialFail:        count(member.DialFail),
		PassiveAnswered: count(member.PassiveAnswered),
		PassiveFailed:   count(member.PassiveFailed),
		RecentAnswered:  count(member.RecentAnswered),
		RecentFailed:    count(member.RecentFailed),

		LastOkMs:        moment(member.LastOK),
		LastProbeMs:     moment(member.LastProbe),
		LastFailureMs:   moment(member.LastFailure),
		CooldownUntilMs: moment(member.CooldownUntil),
		SuspectUntilMs:  moment(member.SuspectUntil),
		LastError:       &member.LastError,
	}
}
