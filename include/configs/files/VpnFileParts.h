// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

#include <cstddef>

namespace Configs {
    class openconnect;
}

// What the readers in src/configs/files share; the rest of the program needs only VpnFiles.h.
namespace Configs::VpnFile {
    // Blanks separate the words, quotes hold one together, and a backslash takes the next character as it is.
    // Where a word would start, # and ; begin a comment that lasts to the end of the line.
    QStringList Words(QStringView text);

    // The sentences for the user, in the order of the file. Without a list they go nowhere.
    class Remarks {
    public:
        explicit Remarks(QStringList *list) : list(list) {}

        void add(const QString &sentence) const;

        // Whether the value may be used: a validator found no problem. Otherwise the user is told why it is left out.
        [[nodiscard]] bool accept(const QString &option, const QString &value, const QString &problem) const;

        // The files have bare seconds where the core wants "30s". Empty for 0 and for what is no time.
        [[nodiscard]] QString duration(const QString &option, const QString &value) const;

    private:
        QStringList *list;
    };

    // Finds the row for each of the names that stand, separated by single blanks, in its `names`.
    template <class Row, std::size_t count>
    QHash<QString, const Row *> ByName(const Row (&rows)[count]) {
        QHash<QString, const Row *> found;
        for (const auto &row : rows) {
            for (const auto &name : QString::fromLatin1(row.names).split(QLatin1Char(' '))) found.insert(name, &row);
        }
        return found;
    }

    // Takes the first usable host of an AnyConnect profile.
    bool ReadAnyConnectHost(const QString &xml, openconnect &out, const Remarks &remarks);
}
