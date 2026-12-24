// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/DataPlace.h"

#include "include/base/Log.h"
#include "include/engine/headless/FolderOwners.h"
#include "include/sys/ServiceManager.hpp"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryFile>

#include <utility>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Headless {
    namespace {
        QString shownPath(const QString &path) {
            return QDir::toNativeSeparators(path);
        }

#ifdef Q_OS_UNIX
        QString reasonOf(int error) {
            return QString::fromLocal8Bit(std::strerror(error));
        }

        // Creates the folder and those above it, each closed to others from the first moment: nobody can slip a database in.
        // Returns what went wrong.
        QString createPrivately(const QString &path) {
            QStringList missing;
            struct stat found{};
            for (auto current = path; ::lstat(QFile::encodeName(current).constData(), &found) != 0;) {
                if (const int error = errno; error != ENOENT) return QStringLiteral("cannot inspect %1: %2").arg(current, reasonOf(error));
                missing.prepend(current);
                const auto above = QFileInfo(current).path();
                if (above == current) break;
                current = above;
            }
            for (const auto &folder : std::as_const(missing)) {
                if (::mkdir(QFile::encodeName(folder).constData(), S_IRWXU) == 0) continue;
                if (const int error = errno; error != EEXIST) return QStringLiteral("could not create %1: %2").arg(folder, reasonOf(error));
            }
            return {};
        }

        // Returns what forbids to use the folder. Only root is that strict: it has the most to lose. A foreign owner is
        // normal in a container, or when somebody uses sudo on a folder of their own.
        QString checkOwners(const QString &path) {
            const auto owners = FolderOwners::of(path);
            if (owners.error != 0) return QStringLiteral("cannot inspect %1: %2").arg(path, reasonOf(owners.error));
            if (!owners.isFolder) return QStringLiteral("%1 exists and is not a directory").arg(path);
            const bool root = ::geteuid() == 0;
            if (!owners.openings.isEmpty()) {
                const auto openings = owners.openings.join(QStringLiteral("; "));
                if (root) {
                    return QStringLiteral("refusing to run as root with %1: %2. It holds the settings that name the programs FenOsa starts, "
                                          "so only its owner may write to it (chmod go-w it, or pass another --data-dir)")
                        .arg(path, openings);
                }
                LOG_WARN(QStringLiteral("%1: %2, so other users can change FenOsa's settings, which name the programs it starts").arg(path, openings));
            }
            if (owners.owner != ::geteuid()) {
                LOG_WARN(QStringLiteral("%1 is owned by uid %2, who controls FenOsa's settings, which name the programs it starts%3")
                             .arg(path, QString::number(owners.owner), root ? QStringLiteral(" as root") : QString()));
            }
            return {};
        }

        bool hasHome(const QProcessEnvironment &env) {
#ifdef Q_OS_LINUX
            if (QDir::isAbsolutePath(env.value(QStringLiteral("XDG_CONFIG_HOME")))) return true;
#endif
            const auto home = QDir::cleanPath(env.value(QStringLiteral("HOME")));
            return !home.isEmpty() && home != QLatin1String("/");
        }
#endif

#ifdef Q_OS_WIN
        // The folder of the service must not exist for a moment with the rights of its parent, where every user may write.
        // Returns what went wrong.
        QString createLocked(const QString &path) {
            const bool isNew = !QFileInfo::exists(path);
            QString why;
            if (!Sys::ServiceManager::SecureDataDir(path, isNew, &why)) return QStringLiteral("%1: %2").arg(shownPath(path), why);
            const auto everything = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
            if (!isNew || QDir(path).isEmpty(everything)) return {};
            return QStringLiteral("%1 gained files from another process while it was being created; remove it").arg(shownPath(path));
        }
#endif

        // A new file with a name that nobody can guess: a link that somebody has laid there is not followed.
        QString tryToWrite(const QString &path) {
            QTemporaryFile file(QDir(path).absoluteFilePath(QStringLiteral(".fenosa-write-test-XXXXXX")));
            return file.open() ? QString() : QStringLiteral("%1 is not writable: %2").arg(shownPath(path), file.errorString());
        }
    } // namespace

    DataPlace::DataPlace(const QString &chosen, bool service, const QProcessEnvironment &env)
        : m_chosen(chosen), m_service(service), m_env(env) {}

    bool DataPlace::wrong(const QString &problem) const {
        m_problem = problem;
        return false;
    }

    Fenosa::DataFolder DataPlace::folder() const {
        const QDir root(m_path);
        return {.root = root, .config = root.absoluteFilePath(QStringLiteral("config")), .own = true};
    }

    // ---- Which folder ----

    bool DataPlace::take(const QString &path, const QString &source) {
        if (path.isEmpty()) return false;
        m_path = path;
        m_source = source;
        return true;
    }

    bool DataPlace::takeVariable(const char *variable, const QString &value) {
        return !value.isEmpty() && take(QDir::current().absoluteFilePath(value), QLatin1String(variable));
    }

    bool DataPlace::find() {
        const bool found = take(m_chosen, QStringLiteral("--data-dir")) ||
                           takeVariable("FENOSA_DATA_DIR", m_env.value(QStringLiteral("FENOSA_DATA_DIR"))) || takeSystemFolder() || takeUserFolder();
        if (!found) return false;
        m_path = QDir::cleanPath(m_path);
        return !m_path.isEmpty() || wrong(QStringLiteral("no data directory could be determined; pass --data-dir DIR"));
    }

    // The folder that the system sets aside for a service.
    bool DataPlace::takeSystemFolder() {
#ifdef Q_OS_WIN
        m_isSystemFolder = take(Sys::ServiceManager::SystemDataDir(m_service), QStringLiteral("ProgramData default"));
        return m_isSystemFolder;
#else
        // systemd names all folders of the unit; the first is ours.
        if (takeVariable("STATE_DIRECTORY", m_env.value(QStringLiteral("STATE_DIRECTORY")).section(QLatin1Char(':'), 0, 0))) return true;
        if (::geteuid() != 0) return false;
#if defined(Q_OS_LINUX)
        return take(QStringLiteral("/var/lib/fenosa"), QStringLiteral("root default"));
#elif defined(Q_OS_MACOS)
        return take(QStringLiteral("/Library/Application Support/FenOsa"), QStringLiteral("root default"));
#else
        return false;
#endif
#endif
    }

    bool DataPlace::takeUserFolder() {
#ifdef Q_OS_UNIX
        // Qt would answer /.config/FenOsa.
        if (!hasHome(m_env)) {
            return wrong(QStringLiteral("HOME is not set (or is /), so there is no per-user data directory; pass --data-dir DIR or set "
                                        "FENOSA_DATA_DIR"));
        }
#endif
        // Whether there is one is judged by find().
        m_path = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        m_source = QStringLiteral("user config");
        return true;
    }

    // ---- Its state ----

    bool DataPlace::isNoFile(const QString &path) const {
        const QFileInfo info(path);
        return !info.exists() || info.isDir() || wrong(QStringLiteral("%1 exists and is not a directory").arg(shownPath(path)));
    }

    bool DataPlace::inspect() const {
        return isNoFile(m_path);
    }

    bool DataPlace::prepareOne(const QString &path) const {
#ifdef Q_OS_UNIX
        for (const auto step : {createPrivately, checkOwners}) {
            if (const auto problem = step(path); !problem.isEmpty()) return wrong(problem);
        }
#else
        if (!isNoFile(path)) return false;
        if (!QDir().mkpath(path)) return wrong(QStringLiteral("could not create %1").arg(shownPath(path)));
#endif
        const auto problem = tryToWrite(path);
        return problem.isEmpty() || wrong(problem);
    }

    bool DataPlace::prepare() const {
#ifdef Q_OS_WIN
        if (m_isSystemFolder) {
            if (!isNoFile(m_path)) return false;
            if (const auto problem = createLocked(m_path); !problem.isEmpty()) return wrong(problem);
        }
#endif
        if (!prepareOne(m_path) || !prepareOne(folder().config)) return false;
#ifdef Q_OS_WIN
        if (m_isSystemFolder) return true;
        if (const auto who = Sys::ServiceManager::UsersCanWriteDataDir(m_path); !who.isEmpty()) {
            LOG_WARN(QStringLiteral("%1: %2 can write to it, so other users can change FenOsa's settings, which name the programs it starts")
                         .arg(shownPath(m_path), who));
        }
#endif
        return true;
    }
} // namespace Headless
