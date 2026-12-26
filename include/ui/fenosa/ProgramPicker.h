// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QStringList>
#include <functional>
#include <optional>

class QWidget;
class QListWidgetItem;

namespace Fenosa {
    // By what a rule recognises a program. The values are spelled the way the core compares them.
    enum class ProgramMatch {
        Name,   // process_name
        File,   // process_path
        Folder, // process_path_regex: everything below the folder the program is installed in
    };

    // Snapshot of the open list only. A saved checkmark is never a new choice.
    struct SavedPrograms {
        QHash<QString, bool> files, names, folders;
        void mark(QListWidgetItem *item, const QString &name, const QString &path,
                  std::optional<ProgramMatch> mode = {}) const;
        static bool pending(const QListWidgetItem *item);
    };

    // Queue the first scan once the engine is ready. Both entry points run on the UI thread.
    void warmProgramPicker();

    // Offers the programs that run or have used the network. `chosen` is called with at least one value, or not at all.
    // paths[i] is the source executable for values[i], or empty if its location is unknown.
    using ProgramsChosen = std::function<void(ProgramMatch match, const QStringList &values, const QStringList &paths)>;
    void pickPrograms(QWidget *parent, SavedPrograms saved, ProgramsChosen chosen);
} // namespace Fenosa
