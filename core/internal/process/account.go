// FenOsa · 2026-12-23 · GPL-3.0

package process

import (
	"slices"
	"strconv"
)

// account is whom the extra core runs as when our core is root.
type account struct {
	uid, gid uint32
	groups   []uint32
}

// accountOf gives the program the ids of the user who started the core. The kill switch lets programs through by their
// primary group, so while it is in use that group comes first, and the user's own one moves to the other groups to keep
// the program's access to files.
func accountOf(uid, gid int, memberOf []string, guardGroup *uint32) account {
	user := account{uid: uint32(uid), gid: uint32(gid)}
	for _, id := range memberOf {
		if number, err := strconv.ParseUint(id, 10, 32); err == nil {
			user.groups = append(user.groups, uint32(number))
		}
	}
	if len(user.groups) == 0 {
		user.groups = []uint32{user.gid}
	}
	if guardGroup == nil {
		return user
	}
	if !slices.Contains(user.groups, user.gid) {
		user.groups = append(user.groups, user.gid)
	}
	user.gid = *guardGroup
	return user
}

// forUser replaces what root's environment says about its owner.
func forUser(environment []string, home, name string) []string {
	kept := without(environment, func(name string) bool {
		return name == "HOME" || name == "USER" || name == "LOGNAME"
	})
	return append(kept, "HOME="+home, "USER="+name, "LOGNAME="+name)
}
