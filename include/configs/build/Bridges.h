// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

// sing-box and Xray hand traffic to each other over SOCKS on the loopback address, each time with
// a port and a password of its own.
namespace Configs::Building {
    struct BridgeEndpoint {
        int port = -1;
        QString password;
        QString host = QStringLiteral("127.0.0.1");

        // The two ends, in the words of either core.
        [[nodiscard]] QJsonObject singInbound(const QString &tag) const;
        [[nodiscard]] QJsonObject singOutbound() const;
        [[nodiscard]] QJsonObject xrayInbound(const QString &tag) const;
        [[nodiscard]] QJsonObject xrayOutbound(const QString &tag) const;
    };

    struct Bridge {
        enum class Kind { SingToXray, XrayToSing, XrayWholeConfig };

        Kind kind = Kind::SingToXray;
        BridgeEndpoint endpoint;
        QString target; // the outbound on the far side that takes the traffic
    };

    // How a listener of sing-box is called: after the outbound behind it, or, where tests of many
    // servers share a configuration, after its port.
    enum class BridgeNames { ByTarget, ByPort };

    class BridgeSet {
    public:
        void add(const QList<Bridge> &bridges) { all_.append(bridges); }

        [[nodiscard]] QJsonArray singInbounds(BridgeNames names) const;
        [[nodiscard]] QJsonArray singRules(BridgeNames names) const;
        [[nodiscard]] QJsonArray xrayInbounds() const;
        [[nodiscard]] QJsonArray xrayRules() const;

    private:
        QList<Bridge> all_;
    };
} // namespace Configs::Building
