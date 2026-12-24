// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Security.h"

#include <QHash>
#include <QObject>

#include "include/configs/common/utils.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/parts/Tls.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    QString DisplayTransportName(const QString &type) {
        static const QHash<QString, QString> names{
            {u""_s, {}}, {u"tcp"_s, {}}, {u"raw"_s, {}},
            {u"ws"_s, u"WebSocket"_s}, {u"httpupgrade"_s, u"HTTPUpgrade"_s}, {u"grpc"_s, u"gRPC"_s},
        };
        const auto name = names.constFind(type);
        return name != names.constEnd() ? *name : type.toUpper();
    }

    SecurityInfo WithPrivateServer(SecurityInfo info, const QString &host) {
        if (!info.isDangerous() || info.publicLeg || !IsPrivateHost(host)) return info;
        info.label = QObject::tr("Private");
        info.level = SecurityLevel::Secure;
        info.compromised = false;
        return info;
    }

    SecurityInfo SecurityOf(const TLS *tls, const QString &transport) {
        SecurityInfo info{.transport = transport};
        if (tls == nullptr) {
            info.label = QObject::tr("Raw");
            info.level = SecurityLevel::None;
        } else if (tls->insecure && !tls->reality.enabled && !tls->isPinned()) {
            info.label = QObject::tr("Insecure TLS");
            info.level = SecurityLevel::Weak;
        } else {
            info.label = tls->reality.enabled ? QObject::tr("Reality") : QObject::tr("TLS");
            info.level = SecurityLevel::Secure;
            // The keys of REALITY and pins do without an authority.
            info.caVerified = !tls->reality.enabled && !tls->isPinned();
        }
        return info;
    }

    SecurityInfo SecurityOf(const xrayStreamSetting &stream) {
        SecurityInfo info{.transport = stream.IsXdns() ? u"XDNS"_s : DisplayTransportName(stream.network)};
        const bool isReality = stream.security == "reality"_L1;
        const bool isProtected = isReality || stream.security == "tls"_L1;
        info.label = isReality ? QObject::tr("Reality") : isProtected ? QObject::tr("TLS") : QObject::tr("Raw");
        info.level = isProtected ? SecurityLevel::Secure : SecurityLevel::None;
        return info;
    }

    SecurityInfo WithXrayDownloadLeg(SecurityInfo info, const QString &host, const QList<QJsonObject> &leg) {
        if (leg.isEmpty() || info.level == SecurityLevel::Unknown) return info;
        QString server;
        const auto protection = XrayDownloadLegProtection(leg, server);
        if (protection == XrayLegProtection::Verified || IsPrivateHost(server)) return info;
        const bool isPlain = protection == XrayLegProtection::Plain;
        const auto level = isPlain ? SecurityLevel::None : SecurityLevel::Weak;
        // Said already, and in a way that counts: a server in the local network would be called private.
        if (info.isDangerous() && !IsPrivateHost(host) && info.level <= level) return info;
        info.label = isPlain ? QObject::tr("Raw download") : QObject::tr("Insecure TLS download");
        info.level = level;
        info.caVerified = false;
        info.publicLeg = true;
        return info;
    }
} // namespace Configs
