// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/BackupParts.h"

#include <QByteArray>
#include <QString>

#include <optional>
#include <string>

namespace Engine {
    // The database of a backup as a file of its own. The file is gone together with this object.
    class BackupDatabase {
    public:
        // The purpose is the beginning of the file's name.
        explicit BackupDatabase(const QString &purpose);
        ~BackupDatabase();
        Q_DISABLE_COPY_MOVE(BackupDatabase)

        [[nodiscard]] std::string path() const { return file.toStdString(); }

        // The bytes of the file; nothing when it cannot be read.
        [[nodiscard]] std::optional<QByteArray> content() const;

        // Fills the file from an archive and makes sure that SQLite finds a sound database in it. Returns an error text.
        [[nodiscard]] QString take(const QByteArray &data) const;

        // What the chosen parts have that FenOsa does not accept from a remote client: programs to run, local files to read,
        // subscriptions that are not on the web. Returns the refusal, empty when there is nothing of the kind.
        [[nodiscard]] QString refusalForRemote(const Configs::BackupParts &parts) const;

    private:
        QString file;

        [[nodiscard]] QString problems() const;
    };
}
