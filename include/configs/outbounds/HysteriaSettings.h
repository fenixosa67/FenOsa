// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/hysteria.h"

// The settings of Hysteria under the names that profiles and links have for them.
namespace Configs {
    // The two versions have different ones.
    const Wire::Table<hysteria> &HysteriaSettings(bool isFirst);
    // Objects of their own in profiles of the second version.
    const Wire::Table<hysteria> &HysteriaDisguise();
    const Wire::Table<hysteria> &HysteriaRealm();
    const Wire::Table<hysteria> &HysteriaPortMapping();

    // The first version sends its secret as it is, or as the bytes that a base64 text stands for. The last one given counts.
    struct HysteriaAuthForm {
        QString type, inJson, inLinks;
    };
    const QList<HysteriaAuthForm> &HysteriaAuthForms();

    // Number or text.
    QString HysteriaHopText(const QJsonValue &time);

    // The first version had names of its own for three settings of QUIC. Those that all servers have now come first.
    void TakeFirstQuic(Quic &quic, const QString &connectionWindow, const QString &streamWindow, bool isMtuFixed);
    // A window in the only form it knew, a number of bytes. Empty for any other.
    QString WindowInBytes(const QString &window);

    // It only ever ran over UDP that was not disguised as anything else.
    void RefuseHysteriaTransport(const QString &name, const QString &field);

    // Panels describe in links what Xray would lay over the connection. The link's own settings win.
    void ReadHysteriaFinalmask(hysteria &server, const QJsonObject &finalmask, const QString &key);
} // namespace Configs
