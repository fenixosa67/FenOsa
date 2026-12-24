// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/WebDavBackup.h"
#include "include/engine/services/WebDavClient.h"
#include "include/engine/services/WebDavListing.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace Engine::WebDav {
    // The folder with the backups. Everything here throws a Failure when it does not work out.
    class Folder {
    public:
        explicit Folder(const WebDavBackup::Config &config);

        [[nodiscard]] Client &server() { return client; }
        [[nodiscard]] QUrl fileUrl(const QString &name) const;

        // Creates the folder and those above it, unless they are there.
        void create();

        // Without a folder there are no backups.
        QList<File> backups();

    private:
        Client client;
        QUrl base;
        QStringList levels; // encoded paths from the topmost of our folders to the one with the backups, each with a '/' at the end

        [[nodiscard]] QUrl at(const QString &encodedPath) const;
        Answer look(const QUrl &folder, const QByteArray &depth);
        bool exists(const QUrl &folder);
    };
}
