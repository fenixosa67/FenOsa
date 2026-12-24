// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/ProcessRules.h"

#include <algorithm>

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>

#include "include/database/DatabaseManager.h"
#include "include/database/TrafficStatsRepo.h"

namespace Configs::ProcessRules {
    using namespace Qt::StringLiterals;

    namespace {
        bool isOfWindows(const QString &path) {
            return path.startsWith(uR"(\\)"_s) || (path.size() >= 3 && path.at(0).isLetter() && path.sliced(1, 2) == uR"(:\)"_s);
        }

        // Where Windows keeps something, without a separator at the end.
        QString windowsFolder(const char *variable, const QString &usual) {
            auto folder = qEnvironmentVariable(variable, usual);
            while (folder.endsWith(u'\\')) folder.chop(1);
            return folder;
        }

        QString windowsItself() { return windowsFolder("SystemRoot", uR"(C:\Windows)"_s); }

        // A path in pieces: the folders from the outside to the inside, and the program.
        struct Path {
            QChar separator;
            QStringList pieces;

            explicit Path(const QString &text) : separator(isOfWindows(text) ? u'\\' : u'/'), pieces(text.split(separator)) {}

            [[nodiscard]] qsizetype folderCount() const { return pieces.size() - 1; }
            [[nodiscard]] QString outer(qsizetype count) const { return pieces.first(count).join(separator); }
        };

        // A folder with another name after each update. `pattern` fits all of its names; when it is empty,
        // the folder around it holds nothing but the versions.
        struct ChangingFolder {
            qsizetype place = -1;
            QString pattern;
        };

        ChangingFolder changingFolderOf(const Path &path) {
            static const QRegularExpression version(uR"(^(?:app-|v)?\d+(?:\.\d+)+(?:[-+_.][0-9A-Za-z.]+)?$)"_s);
            static const QRegularExpression snapRevision(uR"(^(?:x?\d+|current)$)"_s);
            // Name_1.21.2911.0_x64__publisher
            static const QRegularExpression storePackage(uR"(^(.+?)_\d+(?:\.\d+)+_[^_]*__([0-9A-Za-z]+)$)"_s);
            constexpr auto imageMount = ".mount_"_L1; // then six letters of its name and six of chance

            const auto &pieces = path.pieces;
            const auto anything = u"[^"_s + QuoteMeta(path.separator) + u']';
            for (qsizetype i = 1; i < path.folderCount(); ++i) {
                const auto &name = pieces.at(i);
                if (pieces.at(i - 1).compare("WindowsApps"_L1, Qt::CaseInsensitive) == 0) {
                    if (const auto package = storePackage.match(name); package.hasMatch()) {
                        return {i, QuoteMeta(package.captured(1) + u'_') + anything + u'+' + QuoteMeta(u"__"_s + package.captured(2))};
                    }
                }
                if (name.startsWith(imageMount) && name.size() > imageMount.size() + 6) return {i, QuoteMeta(name.chopped(6)) + anything + u'*'};
                const bool isSnap = i == 3 && pieces.at(0).isEmpty() && pieces.at(1) == "snap"_L1; // /snap/name/revision
                if ((isSnap && snapRevision.match(name).hasMatch()) || version.match(name).hasMatch()) return {i, {}};
            }
            return {};
        }

        class Spellings {
        public:
            void add(const QString &value) {
                if (value.isEmpty()) return;
                right_.insert(value);
                byLetters_.insert(value.toLower(), value);
            }
            [[nodiscard]] QString correct(const QString &value) const {
                return right_.contains(value) ? QString() : byLetters_.value(value.toLower());
            }

        private:
            QSet<QString> right_;
            QHash<QString, QString> byLetters_;
        };

        struct Programs {
            QMutex mutex;
            Spellings names, paths;
            qint64 readAt = 0;

            // Those that have been online are in the statistics.
            void readStatistics() {
                const auto now = QDateTime::currentSecsSinceEpoch();
                if (now - readAt < 60 || dataManager == nullptr || dataManager->trafficStatsRepo == nullptr) return;
                readAt = now;
                for (const auto &program: dataManager->trafficStatsRepo->GetAllAppMeta()) {
                    names.add(program.process_name);
                    paths.add(program.last_path);
                }
            }
        };
        Programs seenPrograms;
    } // namespace

    QString QuoteMeta(const QString &text) {
        QString quoted;
        for (const auto letter: text) {
            if (uR"(\.+*?()|[]{}^$)"_s.contains(letter)) quoted.append(u'\\');
            quoted.append(letter);
        }
        return quoted;
    }

    QString FolderPattern(const QString &text, QString *folder) {
        const Path path(text);
        if (path.folderCount() < 1) return {};
        const auto everythingIn = [&](qsizetype count, const QString &inner = {}) {
            if (folder != nullptr) *folder = path.outer(inner.isEmpty() ? count : count + 1);
            const auto separator = QuoteMeta(path.separator);
            const auto pattern = u'^' + QuoteMeta(path.outer(count)) + separator;
            return inner.isEmpty() ? pattern : pattern + inner + separator;
        };
        // A program of macOS is a folder itself, and may have others inside.
        for (qsizetype i = 0; i < path.folderCount(); ++i) {
            if (path.pieces.at(i).endsWith(".app"_L1, Qt::CaseInsensitive)) return everythingIn(i + 1);
        }
        const auto changing = changingFolderOf(path);
        return changing.place < 0 ? everythingIn(path.folderCount()) : everythingIn(changing.place, changing.pattern);
    }

    bool HasVersionedFolder(const QString &path) { return changingFolderOf(Path(path)).place >= 0; }

    bool IsSharedHost(const QString &name) {
        static const QSet<QString> hosts{
            u"java"_s, u"javaw"_s, u"node"_s, u"nodejs"_s, u"bun"_s, u"deno"_s, u"ruby"_s, u"perl"_s, u"php"_s, u"dotnet"_s,
            u"cmd"_s, u"powershell"_s, u"pwsh"_s, u"bash"_s, u"sh"_s, u"zsh"_s, u"wscript"_s, u"cscript"_s, u"mshta"_s,
            u"svchost"_s, u"dllhost"_s, u"rundll32"_s, u"msedgewebview2"_s, u"electron"_s,
            u"com.apple.webkit.networking"_s, u"nsurlsessiond"_s,
        };
        static const QRegularExpression python(u"^python(?:[0-9.]*w?|w[0-9.]*)$"_s);
        auto host = name.toLower();
        if (host.endsWith(".exe"_L1)) host.chop(4);
        return hosts.contains(host) || python.match(host).hasMatch();
    }

    bool IsSystemProgram(const QString &path) {
        if (isOfWindows(path)) return path.startsWith(windowsItself() + u'\\', Qt::CaseInsensitive);
        static const QStringList folders{u"/usr/sbin/"_s, u"/sbin/"_s, u"/usr/lib/systemd/"_s, u"/lib/systemd/"_s,
                                         u"/usr/libexec/"_s, u"/System/"_s, u"/Library/Apple/"_s};
        return std::ranges::any_of(folders, [&path](const QString &folder) { return path.startsWith(folder); });
    }

    bool IsSharedFolder(const QString &folder) {
        if (!isOfWindows(folder)) {
            static const QStringList shared{u"/usr/bin"_s, u"/bin"_s, u"/usr/sbin"_s, u"/sbin"_s, u"/usr/local/bin"_s, u"/usr/libexec"_s,
                                            u"/usr/lib"_s, u"/usr/lib64"_s, u"/opt"_s, u"/Applications"_s, u"/tmp"_s};
            return shared.contains(folder);
        }
        const auto windows = windowsItself();
        const QStringList shared{windows, windows + uR"(\System32)"_s, windows + uR"(\SysWOW64)"_s,
                                 windowsFolder("ProgramFiles", uR"(C:\Program Files)"_s),
                                 windowsFolder("ProgramFiles(x86)", uR"(C:\Program Files (x86))"_s)};
        return shared.contains(folder, Qt::CaseInsensitive);
    }

    void Learn(const QStringList &names, const QStringList &paths) {
        const QMutexLocker lock(&seenPrograms.mutex);
        for (const auto &name: names) seenPrograms.names.add(name);
        for (const auto &path: paths) seenPrograms.paths.add(path);
    }

    QString KnownSpelling(const QString &attribute, const QString &value) {
        const QMutexLocker lock(&seenPrograms.mutex);
        seenPrograms.readStatistics();
        return (attribute == "process_name"_L1 ? seenPrograms.names : seenPrograms.paths).correct(value);
    }
} // namespace Configs::ProcessRules
