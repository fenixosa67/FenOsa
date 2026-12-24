// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/WebDavBackup.h"
#include "include/engine/services/WebDavFolder.h"

#include <QJsonArray>
#include <QJsonObject>

namespace Engine::WebDav {
    // The list that FenOsa keeps next to the backups on the server: who made each of them, when, and what is in it. Several devices
    // change it, and maybe newer versions with more to say, so whatever is not understood here stays as it is.
    // Everything here throws a Failure when it does not work out.
    class Index {
    public:
        explicit Index(Folder &backupFolder) : folder(backupFolder) {}

        QList<WebDavBackup::Entry> entries();

        // Both also take backups off the list that are no longer in the folder.
        void add(const WebDavBackup::Entry &entry);
        void remove(const QString &file);

    private:
        // The list as it was when it was read.
        struct State {
            QJsonObject root;
            bool exists = false;
            QByteArray etag;
        };

        Folder &folder;

        State read();
        // Replaces the entry of the file, by nothing if there is no new one.
        void update(const QString &file, const QJsonObject &entry);
        QJsonArray updated(const QJsonArray &old, const QString &file, const QJsonObject &entry);
        Answer write(const QJsonObject &root, const Http::Headers &condition);
    };

    // Whether a comes before b in a list with the newest first. Those without a date come last.
    inline bool IsNewer(const QDateTime &a, const QDateTime &b) { return a.isValid() && (!b.isValid() || a > b); }
}
