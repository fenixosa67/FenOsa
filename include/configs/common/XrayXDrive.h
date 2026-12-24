// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "include/configs/common/XrayReport.h"

// "xdriveSettings" of Xray: both ends leave files for each other in a storage, and never talk directly.
namespace Configs {
    inline const QStringList XrayXDriveServices = {"google-drive", "s3", "template", "local"};

    class xrayXDrive {
    public:
        QString service = QStringLiteral("google-drive");
        QString remoteFolder;
        QStringList secrets;
        QJsonObject templateSpec;

        QString s3Endpoint;
        QString s3Region;
        QString s3Bucket;
        bool s3PathStyle = true;

        // Where to connect instead of the storage itself. Xray has them beside the settings, not in them.
        QString frontAddress;
        int frontPort = 0;

        // Zero leaves the value to Xray.
        qint64 segmentBytes = 0;
        qint64 flushIntervalMs = 0;
        qint64 pollIntervalMs = 0;
        qint64 maxPollIntervalMs = 0;
        qint64 sessionTtlSeconds = 0;
        qint64 concurrency = 0;
        qint64 eagerWindowMs = 0;
        qint64 holeTimeoutMs = 0;
        QJsonObject xmux;

        // There are no links for it, and Clash does not know it.
        void readSaved(const QJsonObject &object);
        [[nodiscard]] QJsonObject saved() const;
        // The storage is what tells two servers apart: their addresses mean nothing.
        void addIdentity(QJsonObject &into) const;
        void check(const XrayReport &report, const XrayReport &stream) const;

    private:
        [[nodiscard]] QString folderProblem() const;
        [[nodiscard]] QString secretsProblem() const;
        [[nodiscard]] QString endpointProblem() const;
        [[nodiscard]] QString regionProblem() const;
        [[nodiscard]] QString bucketProblem() const;
    };
}
