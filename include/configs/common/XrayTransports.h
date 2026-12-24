// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include "include/configs/common/XrayReport.h"
#include "include/configs/parts/Part.h"

// The smaller transports of Xray: "wsSettings", "httpupgradeSettings", "grpcSettings" and "kcpSettings".
namespace Configs {
    // Names and values in turn, which links separate by "|".
    QStringList XrayHeadersFromLink(const QString &text, const QString &key);

    // An HTTP request that turns into something else.
    class XrayUpgradeRequest {
    public:
        QString path;
        QString host;
        // The length of early data, which Xray reads from the end of the path ("/a?ed=2048").
        int ed = 0;
        QStringList headers;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;

    private:
        void takePath(const QString &whole);
    };

    class xrayHttpUpgrade : public XrayUpgradeRequest {
    public:
        void check(const XrayReport &report) const;
    };

    class xrayWS : public XrayUpgradeRequest {
    public:
        int heartbeatPeriod = 0;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
    };

    class xrayGRPC {
    public:
        QString authority;
        QString serviceName;
        bool multiMode = false;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
    };

    // The values that Xray takes when a configuration has none.
    class xrayKCP {
    public:
        qint64 mtu = 1350;
        qint64 tti = 50;
        qint64 uplinkCapacity = 5;
        qint64 downlinkCapacity = 20;
        qint64 cwndMultiplier = 1;
        qint64 maxSendingWindow = 2 * 1024 * 1024;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        void check(const XrayReport &report) const;
    };

    namespace Checks {
        // Xray refuses a Host header, or ignores it.
        QString XrayHeadersHost(const QStringList &pairs);
    }
}
