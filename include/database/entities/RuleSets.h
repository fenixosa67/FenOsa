// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// An entry of a rule's rule_set is the name of a built-in list or the http(s) address of a .srs or .json file.
namespace Configs {
    // The ad-block list: the build adds it while ad blocking is on, and a rule may name it too. Its project publishes to the dist
    // branch; the copy in main/rules is no longer updated.
    inline constexpr auto adblockRuleSetTag = "fenosa-adblocksingbox";
    inline constexpr auto adblockRuleSetUrl = "https://raw.githubusercontent.com/217heidai/adblockfilters/dist/adblocksingbox.srs";

    bool is_rule_set_url(const QString &entry);

    // What sing-box calls the format of the file: "binary" for .srs, "source" for .json; empty for anything else.
    QString rule_set_url_format(const QString &entry);

    // The tag for the core. A name stays as it is; an address becomes the name of its file with the CRC-32 of the address.
    QString get_rule_set_name(const QString &entry);

    // Where a built-in list is downloaded from, without a mirror; empty when there is no such list.
    QString rule_set_list_url(const QString &name);

    // Whether the build can get it at all.
    bool IsKnownRuleSet(const QString &entry);
}
