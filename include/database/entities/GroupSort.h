// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

// What orders the list of a group.
namespace GroupSortMethod {
    // Saved as numbers: new values go to the end.
    enum GroupSortMethod {
        Raw, // no sort: the order made by hand
        ByType,
        ByAddress,
        ByName,
        ByTestResult, // the result that the group has chosen, see Group::test_sort_by
        ById,
        ByTraffic,
        BySecurity,
        ByLatency, // whatever result the group has chosen
    };
}

struct GroupSortAction {
    GroupSortMethod::GroupSortMethod method = GroupSortMethod::Raw;
    bool descending = false;

    bool operator==(const GroupSortAction &) const = default;
};
