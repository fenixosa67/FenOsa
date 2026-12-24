#pragma once

#include "include/ui/fenosa/ProgramFamily.h"
#include "include/ui/fenosa/RoutesModel.h"
#include "include/ui/fenosa/ProgramIcon.h"
#include <QFileInfo>
#include <algorithm>
#include <QHash>
#include <QDir>

namespace FenosaRouting {
    // The catalog is only presentation metadata. The durable rules remain ordinary
    // process names and absolute paths, including individually disabled services.
    struct ProgramCatalog {
        QHash<QString, QString> paths;
        QHash<QString, QString> owners;
        QHash<QString, Fenosa::ProgramFamily> families;

        QString path(const Entry &e) const {
            return e.attr == "process_path" ? e.value : paths.value(e.key());
        }

        void discover(const Entry &e, const QString &source, const QStringList &observed) {
            if (source.isEmpty()) return;
            if (!owners.contains(source)) {
                const auto f = Fenosa::programFamily(source, observed);
                if (!f.mainPath.isEmpty()) {
                    families.insert(f.mainPath, f);
                    owners.insert(source, f.mainPath);
                    owners.insert(f.mainPath, f.mainPath);
                    for (const auto &helper : f.helpers) owners.insert(helper, f.mainPath);
                }
            }
            const auto main = owners.value(source);
            const auto resolved = !main.isEmpty() && QFileInfo(source).fileName() == QFileInfo(main).fileName()
                ? main : source;
            paths.insert(e.key(), resolved);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
            if (e.attr == "process_name")
                paths.insert("process_name:" + QFileInfo(source).fileName(), resolved);
#endif
        }

        // Match legacy name-only rules only when their executable is unambiguous.
        void associate(const QList<Entry> &entries) {
            QHash<QString, QString> byName;
            for (auto it = owners.cbegin(); it != owners.cend(); ++it) {
                const auto name = QFileInfo(it.key()).fileName();
                if (byName.contains(name) && owners.value(byName.value(name)) != it.value())
                    byName[name] = {};
                else if (it.key() == it.value() || !byName.contains(name)) byName[name] = it.key();
            }
            for (const auto &e : entries)
                if (e.attr == "process_name" && !paths.contains(e.key()) && !byName.value(e.value).isEmpty())
                    paths.insert(e.key(), byName.value(e.value));
        }

        QString owner(const Entry &e) const { return owners.value(path(e)); }

        QString edition(const Entry &e) const {
            if (e.attr != "process_path") return {};
            const auto family = families.constFind(owner(e));
            return family == families.cend() ? QString() : family->variants.value(e.value);
        }

        QString icon(const Entry &e) const {
            auto f = families.constFind(owner(e));
            return f == families.cend() ? Fenosa::iconSource(path(e)) : f->iconPath;
        }

        QList<Entry> expanded(const QList<Entry> &input, const QList<Entry> &existing) const {
            QList<Entry> result;
            QSet<QString> named;
            for (const auto &e : existing + input)
                if (e.attr == "process_name") named.insert(e.value);
            QSet<QString> visited;
            for (auto e : input) {
                const auto root = owner(e);
                const auto selected = path(e);
                if (e.attr == "process_path" && !root.isEmpty() && e.value.endsWith(".app", Qt::CaseInsensitive))
                    e.value = root;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
                if (e.attr == "process_name" && !path(e).isEmpty())
                    e.value = QFileInfo(path(e)).fileName();
#endif
                result.append(e);
                if (root.isEmpty() || visited.contains(root) || e.attr == "process_path_regex") continue;
                visited.insert(root);
                const auto &family = families.constFind(root).value();
                QStringList files = family.helpers;
                if (selected != root) files.prepend(root);
                for (const auto &file : files) {
                    // A manually selected name (Discord) must not hide installed
                    // copies with the same executable name (Discord Phoenix).
                    if (!family.variants.contains(file) && named.contains(QFileInfo(file).fileName())) continue;
                    result.append({"process_path", file, e.enabled});
                }
            }
            return result;
        }

        // Reconcile only explicit application roots, never a manually selected helper.
        QList<Entry> missing(const QList<Entry> &current, const QSet<QString> &removed) const {
            QHash<QString, Entry> roots;
            QSet<QString> known, disabledNames;
            for (const auto &e : current) {
                known.insert(e.key());
                if (e.attr == "process_name" && !e.enabled) disabledNames.insert(e.value);
                const auto main = owner(e);
                if (main.isEmpty() || path(e) != main) continue;
                if (!roots.contains(main) || e.attr == "process_path") roots.insert(main, e);
            }
            QList<Entry> additions;
            for (const auto &e : expanded(roots.values(), current)) {
                if (e.attr != "process_path" || known.contains(e.key()) || removed.contains(e.value) ||
                    disabledNames.contains(QFileInfo(e.value).fileName())) continue;
                known.insert(e.key());
                additions.append(e);
            }
            return additions;
        }

        // Return each parent followed by its children. No synthetic rule is saved.
        QHash<QString, QList<Entry>> group(QList<Entry> &rows) const {
            QHash<QString, QList<Entry>> groups;
            QHash<QString, Entry> parents;
            for (const auto &e : std::as_const(rows)) {
                const auto root = owner(e);
                if (root.isEmpty() || path(e) != root) continue;
                if (!parents.contains(root) || e.attr == "process_path") parents.insert(root, e);
            }
            QList<Entry> ordered;
            for (const auto &e : std::as_const(rows)) {
                const auto parent = parents.constFind(owner(e));
                if (parent == parents.cend() || parent->key() == e.key()) ordered.append(e);
                else groups[parent->key()].append(e);
            }
            for (auto &children : groups) {
                // Show alternate main binaries before the long list of helpers.
                std::stable_partition(children.begin(), children.end(), [this](const Entry &e) {
                    return !edition(e).isEmpty() && QFileInfo(e.value).fileName() == QFileInfo(owner(e)).fileName();
                });
            }
            std::sort(ordered.begin(), ordered.end(), [](const Entry &a, const Entry &b) {
                return QFileInfo(a.value).fileName().localeAwareCompare(QFileInfo(b.value).fileName()) < 0;
            });
            rows.clear();
            for (const auto &e : ordered) {
                rows.append(e);
                rows.append(groups.value(e.key()));
            }
            return groups;
        }
    };
}
