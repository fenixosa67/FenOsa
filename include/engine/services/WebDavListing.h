// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>

#include <optional>

namespace Engine::WebDav {
    // A backup as the server sees it.
    struct File {
        QString name;
        qint64 size = -1;   // -1 when the server does not say
        QDateTime modified; // UTC; invalid when the server does not say
    };

    // A name that cannot lead out of the folder and has the ending of a backup.
    bool IsBackupName(const QString &name);

    // The backups in the answer of a PROPFIND for the folder at this address. Nothing when the answer is not a listing.
    std::optional<QList<File>> ReadListing(const QByteArray &xml, const QUrl &folder);
}
