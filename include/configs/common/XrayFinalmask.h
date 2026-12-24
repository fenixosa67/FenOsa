// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>

// "finalmask" of Xray: lists of masks for TCP and UDP that change what a connection looks like. XDNS, a tunnel through DNS, is one too
// and has a file of its own.
namespace Configs {
    // In lower case.
    QString XrayMaskType(const QJsonObject &mask);

    // Rewrites what Xray no longer takes or silently ignores: keys in another case, old names of masks and old forms of xdns.
    // True when there was any of it.
    bool UpgradeXrayFinalmask(QJsonObject &finalmask);

    // mKCP once had a header and a seed of its own, which are masks now. An unknown header is reported under `field`.
    void AddXrayKcpMasks(QJsonObject &finalmask, const QString &field, const QString &header, const QString &domain, const QString &seed);

    // Without the masks that only a server uses: older programs refuse to read them.
    QJsonObject SharedXrayFinalmask(const QJsonObject &finalmask);
}
