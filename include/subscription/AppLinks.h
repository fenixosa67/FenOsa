// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <string_view>

// Links by which web pages hand a subscription to an app: happ://add/…, clash://install-config?url=…,
// sing-box://import-remote-profile?url=…, fenosa://addsub/….
namespace Subscription {
    struct AppLink {
        // The http(s) address of the subscription.
        QString url;
        QString name;
        // Why there is no address: the link is encrypted for its app, or carries nothing usable.
        QString refusal;

        // Not a link of this sort at all.
        [[nodiscard]] bool isNone() const { return url.isEmpty() && refusal.isEmpty(); }
    };

    AppLink OpenAppLink(const QString &link);

    // "vless" for "vless://…"; empty for anything that is no link, such as plain text or "#key: value" notes.
    std::string_view SchemeOf(std::string_view line);

    // "happ://routing/…" describes rules, not a server.
    bool IsRoutingLink(std::string_view line);
}
