// FenOsa · 2026-12-23 · GPL-3.0

package boxmain

import (
	"time"

	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
)

var plainLog bool

// DisableColor takes the colour codes out of sing-box's log for good, for the boxes to come and for what it logs
// outside of them. The window shows the log as it is.
func DisableColor() {
	plainLog = true
	factory, err := log.New(log.Options{
		Options:  option.LogOptions{Output: "stderr", DisableColor: true},
		BaseTime: time.Now(),
	})
	if err == nil {
		log.SetStdLogger(factory.Logger())
	}
}

func withoutColor(options *option.Options) {
	if options.Log == nil {
		options.Log = &option.LogOptions{}
	}
	options.Log.DisableColor = true
}
