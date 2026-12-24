// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>

namespace Configs {
    // The DNS settings that a routing profile can have for itself. The others are the same for all.
    struct RouteDns {
        QString remote_dns = QStringLiteral("https://8.8.8.8/dns-query");
        bool remote_dns_disable_ipv6 = false;
        QString direct_dns = QStringLiteral("localhost");
        bool direct_dns_disable_ipv6 = false;
        QString dns_final_out = QStringLiteral("remote"); // or "direct"
        bool enable_dns_routing = true;
        bool fake_dns = false;
        bool fakeip_disable_ipv6 = false;

        static RouteDns Global();
        // Of the profile in use, or of the one with that number: its own ones or the global ones, which `own` tells.
        static RouteDns Current(bool *own = nullptr);
        static RouteDns OfRoute(int routeId, bool *own = nullptr);

        // What is not in the object keeps its default.
        static RouteDns FromJson(const QJsonObject &json);
        [[nodiscard]] QJsonObject ToJson() const;

        // Why the core cannot use it, translated; empty when it can.
        [[nodiscard]] QString Problem() const;

        bool operator==(const RouteDns &) const = default;
    };
}
