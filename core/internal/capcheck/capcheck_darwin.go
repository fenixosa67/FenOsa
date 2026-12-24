// FenOsa · 2026-12-23 · GPL-3.0

package capcheck

import "os"

// Current looks at the running core.
func Current() Rights { return darwinRights(os.Geteuid() == 0) }

func nftablesUsable() (*bool, string) { return nil, "" }
