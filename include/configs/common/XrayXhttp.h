// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include "include/configs/common/XrayReport.h"
#include "include/configs/parts/Part.h"

// "xhttpSettings" of Xray: the stream as a row of ordinary HTTP requests.
namespace Configs {
    inline const QStringList XrayXHTTPModes = {"auto", "packet-up", "stream-up", "stream-one"};

    class xrayXHTTP {
    public:
        QString host;
        QString path;
        QString mode = QStringLiteral("auto");

        // --- Xray keeps everything else in an object named "extra". ---
        // Names and values in turn.
        QStringList headers;
        // Ranges such as "100-1000" are kept as text.
        QString xPaddingBytes;
        bool xPaddingObfsMode = false;
        QString xPaddingKey;
        QString xPaddingHeader;
        QString xPaddingPlacement;
        QString xPaddingMethod;
        QString uplinkHTTPMethod;
        QString sessionIDPlacement;
        QString sessionIDKey;
        QString sessionIDTable;
        QString sessionIDLength;
        QString seqPlacement;
        QString seqKey;
        QString uplinkDataPlacement;
        QString uplinkDataKey;
        QString uplinkChunkSize;
        bool noGRPCHeader = false;
        bool noSSEHeader = false;
        QString scMaxEachPostBytes;
        QString scMinPostsIntervalMs;
        long long scMaxBufferedPosts = 0;
        QString scStreamUpServerSecs;
        int serverMaxHeaderBytes = 0;
        // The stream settings of the second connection, as JSON.
        QString downloadSettings;
        // What a newer Xray may know.
        QJsonObject rawExtra;

        // --- "xmux" in extra: how requests share connections. ---
        QString maxConcurrency;
        QString maxConnections;
        QString cMaxReuseTimes;
        QString hMaxRequestTimes;
        QString hMaxReusableSecs;
        long long hKeepAlivePeriod = 0;
        QJsonObject rawXmux;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        void check(const XrayReport &report) const;

    private:
        void readExtra(const QJsonObject &extra);
        // False when it is no JSON object, even with the quotes of Python.
        bool readExtraText(const QString &text);
        // Xray refuses to start with these, but takes its own value for an empty one.
        void dropUnusable();
        void moveHostHeader();
        void checkTogether(const XrayReport &extra) const;
    };
}
