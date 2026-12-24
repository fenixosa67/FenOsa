// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

// Helps to write rules about programs so that the core recognizes them.
namespace Configs::ProcessRules {
    // Text as a pattern of the core's kind (RE2). Qt's own escaping also marks letters that are not
    // Latin, and the core refuses that.
    QString QuoteMeta(const QString &text);

    // A pattern for all programs in the folder a program was installed to. Parts of the path that change
    // with every update are left open. `folder` receives the folder to show. Empty without a folder.
    QString FolderPattern(const QString &path, QString *folder = nullptr);

    // The path will be another one after an update.
    bool HasVersionedFolder(const QString &path);

    // Runs all kinds of programs under its own name, as Python or Java do.
    bool IsSharedHost(const QString &name);

    // Belongs to the system.
    bool IsSystemProgram(const QString &path);

    // Holds many programs that have nothing to do with each other.
    bool IsSharedFolder(const QString &folder);

    // Remembers how names and paths of running programs are spelled.
    void Learn(const QStringList &names, const QStringList &paths);

    // The right spelling of a value that differs from it in upper and lower case only; empty when there
    // is nothing to correct. `attribute` is process_name or process_path.
    QString KnownSpelling(const QString &attribute, const QString &value);
} // namespace Configs::ProcessRules
