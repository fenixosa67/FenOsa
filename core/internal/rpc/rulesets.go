// FenOsa · 2026-12-23 · GPL-3.0

package rpc

import (
	"context"
	"errors"

	"FenOsaCore/gen"
	"FenOsaCore/internal/rulesets"
)

// UpdateRuleSets downloads the rule sets of the running box again.
func (c *core) UpdateRuleSets(ctx context.Context, _ *gen.EmptyReq) (*gen.UpdateRuleSetsResponse, error) {
	running := c.box.Load()
	if running == nil {
		return &gen.UpdateRuleSetsResponse{Error: new(errNoInstance.Error())}, nil
	}
	updated, problem := rulesets.UpdateAll(ctx, running.Router())
	return &gen.UpdateRuleSetsResponse{Updated: &updated, Error: &problem}, nil
}

// errNoInstance is the other wording for errNotRunning; the window knows each of them from its own questions.
var errNoInstance = errors.New("no instance is running")
