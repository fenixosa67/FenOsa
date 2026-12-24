// FenOsa · GPL-3.0
#pragma once

#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QVersionNumber>
#include <QSettings>
#include <QtEndian>

#include "include/configs/ProcessRules.h"

namespace Fenosa {
    struct ProgramFamily {
        QString mainPath;
        QString iconPath;
        QStringList helpers;
        // Exact executables in separate installs, including launchers' runtime copies.
        QHash<QString, QString> variants;
    };

    namespace FamilyDiscovery {
#ifdef Q_OS_MACOS
        // Frameworks, bundles and plugins also carry the executable bit. Only
        // MH_EXECUTE images can appear as separate processes in the core.
        inline bool isProgram(const QFileInfo &file) {
            if (!file.isExecutable()) return false;
            QFile binary(file.filePath());
            if (!binary.open(QIODevice::ReadOnly)) return false;
            auto header = binary.read(24);
            if (header.size() < 24) return false;
            const auto format = qFromBigEndian<quint32>(header.constData());
            if (format == 0xcafebabe || format == 0xcafebabf) {
                // In a universal binary inspect the first architecture.
                const quint64 offset = format == 0xcafebabe
                    ? qFromBigEndian<quint32>(header.constData() + 16)
                    : qFromBigEndian<quint64>(header.constData() + 16);
                if (offset >= quint64(binary.size()) || !binary.seek(qint64(offset))) return false;
                header = binary.read(16);
                if (header.size() < 16) return false;
            }
            const auto magic = qFromLittleEndian<quint32>(header.constData());
            return (magic == 0xfeedfacf || magic == 0xfeedface) && qFromLittleEndian<quint32>(header.constData() + 12) == 2;
        }

        inline QString metadata(const QString &app, const QString &key) {
            const auto plist = app + "/Contents/Info.plist";
            if (!QFileInfo::exists(plist)) return {};
            return QSettings(plist, QSettings::NativeFormat).value(key).toString();
        }

        inline QString mainBinary(const QString &app) {
            const auto name = metadata(app, "CFBundleExecutable");
            if (name.isEmpty() || name.contains('/')) return {};
            const QFileInfo file(app + "/Contents/MacOS/" + name);
            const auto path = file.canonicalFilePath();
            return file.isFile() && file.isExecutable() && path.startsWith(app + "/Contents/") ? path : QString();
        }
#elif defined(Q_OS_WIN)
        inline bool isProgram(const QFileInfo &file) {
            return file.suffix().compare("exe", Qt::CaseInsensitive) == 0;
        }

        inline QString identity(QString name) {
            static const QRegularExpression punctuation(R"([^\p{L}\p{N}]+)");
            return name.toCaseFolded().remove(punctuation);
        }

        // Shortcuts for Squirrel apps such as Discord often target Update.exe.
        // Select the latest installed product binary, never a global updater name.
        inline QString shortcutTarget(const QString &target, const QString &title) {
            const QFileInfo file(target);
            if (file.fileName().compare("Update.exe", Qt::CaseInsensitive) != 0) return target;
            const auto root = file.canonicalPath();
            const auto product = QFileInfo(root).fileName();
            if (product.isEmpty() || identity(title) != identity(product)) return target;
            QString selected;
            QVersionNumber newest;
            QDirIterator versions(root, {"app-*"}, QDir::Dirs | QDir::NoSymLinks);
            while (versions.hasNext()) {
                const auto folder = versions.nextFileInfo();
                if (folder.isJunction()) continue;
                const auto version = QVersionNumber::fromString(folder.fileName().mid(4));
                if (version.isNull() || version <= newest) continue;
                QFileInfo candidate(folder.filePath() + '/' + product + ".exe");
                if (!candidate.isFile() || candidate.isSymLink()) continue;
                selected = candidate.canonicalFilePath();
                newest = version;
            }
            return selected.isEmpty() ? target : selected;
        }

        inline bool shared(const QString &dir) {
            const auto native = QDir::toNativeSeparators(dir);
            if (QDir(dir).isRoot() || Configs::ProcessRules::IsSystemProgram(native) ||
                Configs::ProcessRules::IsSharedFolder(native)) return true;
            static const QSet<QString> common{"windows", "users", "desktop", "downloads", "documents", "temp", "tmp",
                                               "programs", "programdata", "windowsapps", "apps", "games", "common",
                                               "appdata", "local", "roaming", "locallow", "common files", "tools", "bin"};
            if (common.contains(QFileInfo(dir).fileName().toLower())) return true;
            for (const auto &location : {QDir::homePath(), QDir::tempPath(), qEnvironmentVariable("LOCALAPPDATA"),
                                         qEnvironmentVariable("APPDATA"), qEnvironmentVariable("ProgramData")}) {
                if (dir.compare(QDir::fromNativeSeparators(location), Qt::CaseInsensitive) == 0) return true;
            }
            return false;
        }
#endif
    }

#ifdef Q_OS_WIN
#include "include/ui/fenosa/WindowsVariants.h"
#endif

    // Only collect concrete paths. In particular, never turn an updater or a
    // crash handler into a global name rule shared by unrelated applications.
    inline ProgramFamily programFamily(const QString &executable, const QStringList &observed = {}) {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        using namespace FamilyDiscovery;
        if (!QDir::isAbsolutePath(executable)) return {};
        const QString path = QFileInfo(executable).canonicalFilePath();
        if (path.isEmpty()) return {};
        QStringList roots;
        ProgramFamily result;
#ifdef Q_OS_MACOS
        const auto end = (path + '/').indexOf(".app/", 0, Qt::CaseInsensitive);
        if (end < 0) return {};
        QString app = path.left(end + 4);
        const auto bundle = QFileInfo(app).fileName();
        const auto id = metadata(app, "CFBundleIdentifier");
        const auto support = QDir::homePath() + "/Library/Application Support/";
        const auto original = app;
        // A running app may live in a different folder from the icon the user picked.
        // Match its bundle identifier, never the displayed name alone.
        if (!id.isEmpty() && app.startsWith(support, Qt::CaseInsensitive)) {
            for (const auto &base : {QString("/Applications/"), QDir::homePath() + "/Applications/"}) {
                const auto installed = QFileInfo(base + bundle).canonicalFilePath();
                if (!installed.isEmpty() && metadata(installed, "CFBundleIdentifier") == id) {
                    app = installed;
                    break;
                }
            }
        }
        result.mainPath = mainBinary(app);
        if (result.mainPath.isEmpty()) return {};
        result.iconPath = app;
        roots << app;
        const auto addCopy = [&](const QString &dir) {
            if (id.isEmpty() || roots.size() >= 16 || dir.isEmpty() || roots.contains(dir)) return;
            const QFileInfo file(dir);
            if (!file.isDir() || file.isSymLink()) return;
            const auto candidate = file.canonicalFilePath();
            if (candidate.isEmpty() || roots.contains(candidate) ||
                metadata(candidate, "CFBundleIdentifier") != id || mainBinary(candidate).isEmpty()) return;
            roots << candidate;
        };
        addCopy(original);
        if (!id.isEmpty()) {
            for (const auto &hint : observed) {
                const auto pos = hint.indexOf(".app/", 0, Qt::CaseInsensitive);
                if (pos > 0) addCopy(hint.left(pos + 4));
            }
            // Check the product's own data directories only. Release channels and
            // version folders don't have to be called app-* or phoenix-*.
            QStringList folders{QFileInfo(app).completeBaseName(), id, QFileInfo(result.mainPath).fileName()};
            folders.removeDuplicates();
            for (const auto &folder : folders) {
                if (folder.isEmpty() || folder.contains('/') || folder == "." || folder == "..") continue;
                const QFileInfo base(support + folder);
                if (!base.isDir() || base.isSymLink()) continue;
                addCopy(base.filePath() + '/' + bundle);
                QDirIterator dirs(base.filePath(), QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot);
                int left = 384;
                while (dirs.hasNext() && --left >= 0 && roots.size() < 16) {
                    const auto child = dirs.next();
                    addCopy(child.endsWith(".app", Qt::CaseInsensitive) ? child : child + '/' + bundle);
                }
            }
        }
#else
        const QFileInfo selected(path);
        if (!selected.isFile() || !isProgram(selected) || path.startsWith("//")) return {};
        result.mainPath = result.iconPath = QDir::toNativeSeparators(path);
        auto root = selected.absolutePath();
        if (Configs::ProcessRules::IsSharedHost(selected.fileName())) return result;
        const auto product = identity(selected.completeBaseName());
        const auto identifies = [&](const QString &directory) {
            const auto leaf = identity(QFileInfo(directory).fileName());
            return qMin(product.size(), leaf.size()) >= 3 && (leaf.contains(product) || product.startsWith(leaf));
        };
        // Include helpers outside bin only if the enclosing directory identifies the product.
        if (QFileInfo(root).fileName().compare("bin", Qt::CaseInsensitive) == 0 && identifies(QFileInfo(root).absolutePath()))
            root = QFileInfo(root).absolutePath();
        if (shared(root)) return result;
        // Squirrel installs the application in app-x.y.z beside Update.exe.
        auto productDir = root;
        bool dedicated = identifies(root);
        if (windowsVersionFolder(QFileInfo(root).fileName())) {
            const auto parent = QFileInfo(root).absolutePath();
            productDir = parent;
            const QFileInfo updater(parent + "/Update.exe");
            dedicated = identifies(parent) && !shared(parent);
            if (dedicated && updater.isFile() && !updater.isSymLink() && updater.canonicalPath() == parent)
                result.helpers << QDir::toNativeSeparators(updater.canonicalFilePath());
        }
        // The helper may be the first entry read back from disk. Prefer the
        // executable named after the product so grouping is order-independent.
        const QFileInfo primary(root + '/' + QFileInfo(productDir).fileName() + ".exe");
        if (dedicated && primary.isFile() && !primary.isSymLink() && primary.canonicalPath() == root)
            result.mainPath = result.iconPath = QDir::toNativeSeparators(primary.canonicalFilePath());
        roots << root;
        roots << windowsVariants(result.mainPath, observed);
        roots.removeDuplicates();
#endif
        QSet<QString> seen{result.mainPath};
        int total = 64000;
        for (const auto &root : std::as_const(roots)) {
            int budget = qMin(24000, total);
            if (budget <= 0) break;
            QString edition;
            if (root != roots.first()) {
#ifdef Q_OS_MACOS
                edition = QFileInfo(root).dir().dirName();
                const auto program = mainBinary(root);
#else
                edition = QFileInfo(root).fileName();
                const auto program = QDir::toNativeSeparators(root + '/' + QFileInfo(result.mainPath).fileName());
#endif
                if (!program.isEmpty() && !seen.contains(program)) {
                    seen.insert(program);
                    result.helpers << program;
                    result.variants.insert(program, edition);
                }
            }
            QStringList folders{root};
            while (!folders.isEmpty() && budget > 0 && result.helpers.size() < 256) {
                QDirIterator files(folders.takeFirst(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks);
                while (files.hasNext() && budget-- > 0 && result.helpers.size() < 256) {
                    --total;
                    const auto file = files.nextFileInfo();
                    if (file.isDir()) {
#ifdef Q_OS_WIN
                        if (file.isJunction()) continue;
#else
                        if (file.fileName().endsWith(".lproj") || file.fileName() == "ExtraContent" ||
                            file.fileName() == "Headers" || file.fileName() == "_CodeSignature") continue;
#endif
                        folders.append(file.filePath());
                    } else if (file.isFile() && isProgram(file)) {
#ifdef Q_OS_WIN
                        // A portable executable can live among unrelated tools. In an
                        // unrecognised folder require a product-specific helper name.
                        if (root == roots.first() && !dedicated && (product.size() < 3 || !identity(file.completeBaseName()).startsWith(product))) continue;
#endif
                        const auto canonical = file.canonicalFilePath();
                        if (!canonical.startsWith(root + '/')) continue;
                        const auto helper = QDir::toNativeSeparators(canonical);
                        if (!seen.contains(helper)) {
                            seen.insert(helper);
                            result.helpers << helper;
                            if (!edition.isEmpty()) result.variants.insert(helper, edition);
                        }
                    }
                }
            }
        }
        result.helpers.sort(Qt::CaseInsensitive);
        return result;
#else
        Q_UNUSED(executable);
        Q_UNUSED(observed);
        return {};
#endif
    }
}
