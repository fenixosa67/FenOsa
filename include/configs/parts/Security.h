// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

namespace Configs {
    class xrayStreamSetting;
}

namespace Configs {
    class TLS;

    enum class SecurityLevel { Unknown, None, Weak, Secure };

    // How well the way to a server is protected, as the lists show it.
    struct SecurityInfo {
        QString label;
        // What carries it, when that is worth showing.
        QString transport;
        SecurityLevel level = SecurityLevel::Unknown;
        // An authority vouches for the server, which the program's settings can switch off for all servers.
        bool caVerified = false;
        // They have.
        bool compromised = false;
        // A part of the traffic takes another way through the open network, wherever the server itself is.
        bool publicLeg = false;

        [[nodiscard]] bool isDangerous() const { return level == SecurityLevel::None || level == SecurityLevel::Weak; }
        // By the server's own doing.
        [[nodiscard]] bool isInsecure() const { return isDangerous() && !compromised; }
    };

    // Empty for plain TCP.
    QString DisplayTransportName(const QString &type);

    // A server in the local network needs no protection.
    SecurityInfo WithPrivateServer(SecurityInfo info, const QString &host);

    // Without TLS, or with TLS switched off, the way is open.
    SecurityInfo SecurityOf(const TLS *tls, const QString &transport);
    // Of a server that Xray runs, going by the kind of protection only.
    SecurityInfo SecurityOf(const xrayStreamSetting &stream);

    // XHTTP may download over a second connection: the weaker of the two decides. `leg` is what XrayDownloadLeg finds.
    SecurityInfo WithXrayDownloadLeg(SecurityInfo info, const QString &host, const QList<QJsonObject> &leg);
} // namespace Configs
