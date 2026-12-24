// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

// Backups on a WebDAV server: a folder with .fenosabackup files (and .thrbackup ones of older versions) and a list of them,
// fenosa_backups.json. Everything but FromSettings blocks, so it belongs on a worker thread. Functions return an error text in
// the user's language, empty on success.
namespace Engine::WebDavBackup {
    struct Config {
        QString server;
        QString user;
        QString pass;
        QString path; // folders below the server's URL, with '/' between them; empty for "FenOsa"
        bool useProxy = false;
        QString deviceId;
        QString deviceName;
    };

    // What the settings say, and who this device is. Main thread.
    Config FromSettings();

    struct Entry {
        QString file;
        QDateTime createdAt; // UTC; invalid when nobody knows
        qint64 size = -1;    // -1 when nobody knows
        QString sha256;
        QString deviceId;
        QString deviceName;
        QString platform;
        QString appVersion;
        QStringList parts;
        bool indexed = false; // the server's list has it; otherwise all this is guessed from the file itself
    };

    // Reaches the server and creates the folder if it is not there.
    QString Test(const Config &config);

    // Uploads the archive under a new name, which goes to `fileName`, and adds it to the server's list. When only the list could
    // not be changed, the backup is there all the same: `indexWarning` says why then, and nothing is returned.
    QString Upload(const Config &config, const QString &localPath, const QStringList &parts, QString *fileName, QString *indexWarning);

    // The backups in the folder, newest first. `indexWarning` says why their list could not be read.
    QString List(const Config &config, QList<Entry> *entries, QString *indexWarning);

    // Saves the backup as localPath and compares it with what the list says about it. On failure there is no such file.
    QString Download(const Config &config, const Entry &entry, const QString &localPath);

    // Deletes the backup and takes it off the list; `indexWarning` as in Upload.
    QString Delete(const Config &config, const Entry &entry, QString *indexWarning);
}
