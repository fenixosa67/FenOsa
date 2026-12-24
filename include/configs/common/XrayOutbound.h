// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include "include/validation/Validation.h"

// Work on outbounds and whole configurations of Xray as they were written by others or built by FenOsa.
namespace Configs {
    // --- Which way an outbound goes. XHTTP may download over a second connection, its download leg, with settings of its own. ---

    // Sends both connections of an outbound through the outbound with this tag.
    void SetXrayDialerProxy(QJsonObject &outbound, const QString &tag);
    // The outbounds that it goes through.
    QStringList XrayDialerProxyTags(const QJsonObject &outbound);
    // Removes dialerProxy, which names an outbound of the configuration that it came from, and domainStrategy, which would
    // outrank the DNS settings here.
    bool StripXrayDialerState(QJsonObject &stream);
    // Unless the leg names an interface itself.
    void BindXrayDownloadLeg(QJsonObject &outbound, const QString &interfaceName);

    // Turns useSystemCA on wherever TLS is used, unless the outbound decides it itself.
    void UseXraySystemCA(QJsonObject &outbound);

    // The spellings of the download leg in the order in which they are merged. Empty when Xray would not dial one.
    QList<QJsonObject> XrayDownloadLeg(const QJsonObject &outbound);
    enum class XrayLegProtection { Verified, Unverified, Plain };
    XrayLegProtection XrayDownloadLegProtection(const QList<QJsonObject> &leg, QString &server);

    // With a pin or such names Xray checks the peer whatever allowInsecure says. Both are lists between commas.
    bool XrayTlsPinsPeer(const QString &pinnedPeerCertSha256, const QString &verifyPeerCertByName);

    namespace Checks {
        // A leg without an address or a port, or over anything but XHTTP, would crash the core.
        void XrayXHTTPDownloadLeg(Validation::Issues &issues, const QString &at, const QJsonObject &outbound);
    }

    // --- Old configurations ---

    // Rewrites what Xray no longer takes: the lists vnext and servers, the mux of VLESS and VMess beside the settings, and
    // finalRules, blockDelay and proxyProtocol of Freedom. True when there was any of it.
    bool UpgradeXrayOutbound(QJsonObject &outbound);
    // All outbounds of a configuration. Its blackholes become Freedom too.
    bool UpgradeXrayConfig(QJsonObject &config);

    // --- The listeners of a whole configuration ---

    // The tag of the inbound through which FenOsa sends traffic into such a configuration, in place of the listeners it has.
    inline constexpr auto XrayFullConfigBridgeTag = "fenosa-bridge";

    // The listener that other clients send the traffic of the device to. -1 when there is none.
    int XrayClientListenerIndex(const QJsonArray &inbounds);
    // Drops all others. True when there were any.
    bool KeepXrayClientListener(QJsonObject &config);
    // The rules of the configuration know that listener by its tag, and may ask for its user level and what it sniffs.
    void TakeOverXrayListener(QJsonObject &bridgeInbound, const QJsonObject &listener);
}
