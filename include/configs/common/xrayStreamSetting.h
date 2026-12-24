// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include "include/configs/common/ResolverSource.h"
#include "include/configs/common/XrayFinalmask.h"
#include "include/configs/common/XrayObject.h"
#include "include/configs/common/XrayOutbound.h"
#include "include/configs/common/XrayTls.h"
#include "include/configs/common/XrayTransports.h"
#include "include/configs/common/XrayXDrive.h"
#include "include/configs/common/XrayXdns.h"
#include "include/configs/common/XrayXhttp.h"
#include "include/configs/parts/Part.h"

// "streamSettings" of Xray: how a server is reached.
namespace Configs {
    inline const QStringList XrayNetworks = {"raw", "xhttp", "ws", "httpupgrade", "grpc", "kcp", "xdrive"};

    // One of these for every name that Xray knows them by, else the text in lower case.
    QString NormalizeXrayNetwork(const QString &network);

    // Which kind of address to look for where the program connects by itself, in the words of sing-box and of Xray.
    QString getDirectDomainStrategy();
    QString getXrayOutboundDomainStrategy();

    class xrayStreamSetting {
    public:
        QString network = QStringLiteral("raw");
        QString security = QStringLiteral("none");
        // These three are kept as they were written.
        QJsonObject rawSettings;
        QJsonObject finalmask;
        QJsonObject sockopt;

        xrayTLS TLS;
        xrayReality reality;
        xrayXHTTP xhttp;
        xrayWS ws;
        xrayHttpUpgrade httpupgrade;
        xrayGRPC grpc;
        xrayXDrive xdrive;
        xrayKCP kcp;
        // For XDNS, in place of the resolvers in the mask. Xray does not know them.
        ResolverSource xdnsResolvers;

        // False for a transport that FenOsa does not know, and in a link for one that links cannot describe.
        bool readLink(const Wire::LinkIn &link);
        bool readSaved(const QJsonObject &object);
        bool readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        // `owner` is named in what the user's log says about the resolvers.
        [[nodiscard]] BuildResult build(const QString &owner) const;
        void check(Validation::Issues &into, const QString &serverAddress) const;

        [[nodiscard]] bool IsXdns() const;
        // Until now the server was asked for by its address, which was this name.
        void keepName(const QString &name);

    private:
        void readMasks(const Wire::LinkIn &link);
        void readResolvers(const QJsonObject &object);
    };

    namespace Checks {
        QString XrayNetwork(const QString &network);
        QString XrayRealityNetwork(const QString &security, const QString &network);
    }
}
