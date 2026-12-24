// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Log.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QSysInfo>
#include <QThread>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <iterator>
#include <string>

#include "FenOsaVersion.h"
#include "include/startup/CommandLine.h"

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace Logging {
    namespace {
        struct LevelInfo {
            const char *name;
            const char *tag;
            int priority; // syslog's
        };

        // In the order of Level.
        constexpr LevelInfo levels[] = {{"trace", "TRC", 7}, {"debug", "DBG", 7}, {"info", "INF", 6}, {"warn", "WRN", 4},
                                        {"error", "ERR", 3}, {"fatal", "FTL", 3}, {"off", "OFF", 7}};

        const LevelInfo &info(Level level) {
            return levels[std::clamp<size_t>(static_cast<size_t>(level), 0, std::size(levels) - 1)];
        }

        QString now() {
            return QDateTime::currentDateTime().toString(u"yyyy-MM-dd HH:mm:ss.zzz"_s);
        }

        QString body(Level level, const QString &message, const char *file = nullptr, int line = 0) {
            QString text = u"[%1] [%2]"_s.arg(QLatin1StringView(info(level).tag),
                                              QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()), 16));
            if (file != nullptr && line > 0) {
                const QByteArrayView path(file);
                const auto name = path.sliced(std::max(path.lastIndexOf('/'), path.lastIndexOf('\\')) + 1);
                text += u' ' + QString::fromUtf8(name) + u':' + QString::number(line);
            }
            return text + u" | "_s + message;
        }

        // A root process writes into a folder of an ordinary user, who could put a link there and so aim it at any file.
#ifdef Q_OS_UNIX
        bool isPlantedLink(const QString &folder) {
            struct stat about {};
            return ::lstat(QFile::encodeName(folder).constData(), &about) == 0 && S_ISLNK(about.st_mode) && about.st_uid != 0
                   && about.st_uid != ::geteuid();
        }

        bool openEmpty(QFile &file) {
            const int handle = ::open(QFile::encodeName(file.fileName()).constData(),
                                      O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0666);
            if (handle < 0) return false;
            struct stat about {};
            const bool ours = ::fstat(handle, &about) == 0 && S_ISREG(about.st_mode) && about.st_nlink == 1;
            if (ours && ::ftruncate(handle, 0) == 0 && file.open(handle, QFile::WriteOnly, QFile::AutoCloseHandle)) return true;
            if (file.isOpen()) file.close();
            else ::close(handle);
            return false;
        }
#else
        bool isPlantedLink(const QString &) {
            return false;
        }

        bool openEmpty(QFile &file) {
            return file.open(QFile::WriteOnly | QFile::Truncate);
        }
#endif

        void keepNewest(const QString &folder, const QString &pattern, int count) {
            const auto files = QDir(folder).entryInfoList({pattern}, QDir::Files, QDir::Time);
            for (const auto &file : files.mid(count)) QFile::remove(file.absoluteFilePath());
        }

        class StandardError {
        public:
            std::atomic<Level> least = Level::Off;
            std::atomic<StdFormat> format = StdFormat::Auto;

            bool takes(Level level) const {
                return level == Level::Fatal || level >= least.load(std::memory_order_relaxed);
            }

            void write(Level level, const QString &time, const QString &text) {
#ifdef Q_OS_WIN
                if (_fileno(stderr) < 0) return; // a window program that got none
#endif
                const auto wanted = format.load(std::memory_order_relaxed);
                QByteArray bytes = text.toUtf8();
                if (wanted == StdFormat::Journal || (wanted == StdFormat::Auto && isJournal())) {
                    // Per line, and the journal has a clock of its own.
                    const auto priority = '<' + QByteArray::number(info(level).priority) + '>';
                    bytes = priority + bytes.replace('\n', '\n' + priority);
                } else {
                    bytes = time.toUtf8() + ' ' + bytes;
                }
                bytes += '\n';
                const QMutexLocker lock(&m_mutex);
                std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stderr);
                std::fflush(stderr);
            }

        private:
            // JOURNAL_STREAM names the journal's "device:inode". It is inherited, so stderr may lead elsewhere by now.
            static bool isJournal() {
#ifdef Q_OS_UNIX
                static const bool journal = [] {
                    const auto stream = qgetenv("JOURNAL_STREAM").split(':');
                    struct stat about {};
                    if (stream.size() != 2 || ::fstat(::fileno(stderr), &about) != 0) return false;
                    bool device = false, inode = false;
                    return stream[0].toULongLong(&device) == static_cast<qulonglong>(about.st_dev)
                           && stream[1].toULongLong(&inode) == static_cast<qulonglong>(about.st_ino) && device && inode;
                }();
                return journal;
#else
                return false;
#endif
            }

            QMutex m_mutex;
        };

        // The last lines, in an array that never moves: a crash handler reads it.
        class Recent {
        public:
            void add(const QByteArray &line) {
                m_lines[m_added % m_lines.size()] = line;
                ++m_added;
            }

            [[nodiscard]] int size() const { return static_cast<int>(std::min<quint64>(m_added, m_lines.size())); }
            // 0 is the newest.
            [[nodiscard]] const QByteArray &fromEnd(int back) const { return m_lines[(m_added - 1 - back) % m_lines.size()]; }

        private:
            std::array<QByteArray, MAX_RECENT_LINES> m_lines;
            quint64 m_added = 0;
        };

        // fenosa.log, then fenosa.log.1 (newest) to .3. Not thread-safe by itself.
        class RotatingFile {
        public:
            bool open(const QString &path) {
                m_path = path;
                m_file.setFileName(path);
                m_size = 0;
                m_flushed.start();
                return openEmpty(m_file);
            }

            void write(const QByteArray &line, bool flush) {
                m_file.write(line);
                m_file.write("\n", 1);
                m_size += line.size() + 1;
                if (flush || m_flushed.hasExpired(250)) {
                    m_file.flush();
                    m_flushed.start();
                }
                if (m_size >= 4 * 1024 * 1024) rotate();
            }

            [[nodiscard]] QStringList files() const {
                QStringList files;
                for (int i = m_rotations; i > 0; --i) {
                    if (QFile::exists(numbered(i))) files << numbered(i);
                }
                return files << m_path;
            }

            [[nodiscard]] bool isOpen() const { return m_file.isOpen(); }
            void flush() { m_file.flush(); }
            void close() { m_file.close(); }

        private:
            static constexpr int old = 3;

            [[nodiscard]] QString numbered(int i) const { return i == 0 ? m_path : m_path + u'.' + QString::number(i); }

            void rotate() {
                m_file.close();
                QFile::remove(numbered(old));
                for (int i = old; i > 0; --i) QFile::rename(numbered(i - 1), numbered(i));
                m_rotations = std::min(m_rotations + 1, old);
                m_size = 0;
                m_file.setFileName(m_path);
                openEmpty(m_file);
            }

            QString m_path; // QFile loses its name when opened on a Unix descriptor.
            QFile m_file;
            qint64 m_size = 0;
            QElapsedTimer m_flushed;
            int m_rotations = 0; // of this session: files beyond are older
        };

        QByteArrayList header(const QString &folder) {
            // Counts, not the links themselves: one may carry the secret of a subscription, and logs are sent to other people.
            const auto line = Fenosa::CommandLine::parse(QCoreApplication::arguments());
            const auto field = [](const char *name, const QString &value) {
                return "  " + QByteArray(name).leftJustified(10) + ": " + value.toUtf8();
            };
            return {"===== FenOsa session start =====",
                    field("version", QStringLiteral(FENOSA_VERSION)),
                    field("built", QStringLiteral(__DATE__ " " __TIME__)),
                    field("qt", u"%1 (built against %2)"_s.arg(QLatin1StringView(qVersion()), QStringLiteral(QT_VERSION_STR))),
                    field("os", u"%1 (kernel %2)"_s.arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion())),
                    field("arch", QSysInfo::currentCpuArchitecture()),
                    field("pid", QString::number(QCoreApplication::applicationPid())),
                    field("program", line.program),
                    field("options", line.options.isEmpty() ? u"(none)"_s : line.options.join(u' ')),
                    field("opened", u"%1 links, %2 files"_s.arg(line.request.links.size()).arg(line.request.files.size())),
                    field("log dir", folder),
                    "================================"};
        }

        class Journal {
        public:
            StandardError standardError;
            std::atomic<Level> least = Level::Debug;

            QMutex mutex; // for everything below
            QString logFolder, crashFolder, crashedLog;
            bool crashed = false;
#ifdef Q_OS_WIN
            std::wstring nativeCrashFolder;
#endif

            void write(Level level, const QString &text, bool flush) {
                const bool wanted = level >= least.load(std::memory_order_relaxed);
                const bool copied = standardError.takes(level);
                if (!wanted && !copied) return;
                const auto time = now();
                if (wanted) {
                    const auto line = (time + u' ' + text).toUtf8();
                    const QMutexLocker lock(&mutex);
                    keep(line, flush);
                }
                if (copied) standardError.write(level, time, text);
            }

            void start(const QString &dataFolder) {
                const QMutexLocker lock(&mutex);
                if (m_stage == Stage::Open) return;
                m_stage = Stage::Open;
                const QDir data(dataFolder);
                logFolder = data.absoluteFilePath(u"logs"_s);
                crashFolder = data.absoluteFilePath(u"crashes"_s);
#ifdef Q_OS_WIN
                nativeCrashFolder = QDir::toNativeSeparators(crashFolder).toStdWString();
#endif
                QDir().mkpath(logFolder);
                QDir().mkpath(crashFolder);
                const auto early = std::exchange(m_early, {});
                if (isPlantedLink(logFolder)) {
                    if (standardError.takes(Level::Warn)) {
                        standardError.write(Level::Warn, now(), body(Level::Warn, logFolder + u" is a symbolic link of another user; no log files are written"_s));
                    }
                    return;
                }

                const QDir logs(logFolder);
                const auto path = logs.absoluteFilePath(u"fenosa.log"_s);
                m_marker = logs.absoluteFilePath(u"running.marker"_s);
                crashed = QFile::exists(m_marker);
                crashedLog = crashed ? putAside(path) : QString();
                if (!m_file.open(path)) return;
                mark();
                for (const auto &line : header(logFolder)) m_file.write(line, false);
                if (crashed) {
                    auto text = u"previous session did not shut down cleanly"_s;
                    if (!crashedLog.isEmpty()) text += u"; its log was kept at "_s + crashedLog;
                    note(Level::Warn, text);
                }
                if (m_earlyLost) note(Level::Warn, u"some of the first lines were dropped: there were too many before the log could be opened"_s);
                for (const auto &line : early) m_file.write(line, false);
                m_file.flush();

                if (!isPlantedLink(crashFolder)) {
                    for (const auto &pattern : {u"*.dmp"_s, u"*.txt"_s}) keepNewest(crashFolder, pattern, 5);
                }
            }

            void end() {
                const QMutexLocker lock(&mutex);
                if (m_stage != Stage::Open) return;
                m_stage = Stage::Ended;
                if (m_file.isOpen()) {
                    note(Level::Info, u"===== FenOsa session end (clean) ====="_s);
                    m_file.close();
                }
                if (!m_marker.isEmpty()) QFile::remove(m_marker);
            }

            QStringList files() {
                const QMutexLocker lock(&mutex);
                if (!m_file.isOpen()) return {};
                m_file.flush();
                return m_file.files();
            }

            void flushForCrash() {
                const bool locked = mutex.tryLock(200); // the crashed thread may hold it
                if (m_file.isOpen()) m_file.flush();
                if (locked) mutex.unlock();
            }

            Recent recent;

        private:
            enum class Stage { Early, Open, Ended };

            void keep(const QByteArray &line, bool flush) {
                recent.add(line);
                if (m_file.isOpen()) m_file.write(line, flush);
                else if (m_stage == Stage::Early && !(m_earlyLost = m_early.size() >= 2000)) m_early << line;
            }

            void note(Level level, const QString &text) {
                keep((now() + u' ' + body(level, text)).toUtf8(), true);
            }

            // Before this session writes over it.
            QString putAside(const QString &path) const {
                const QFileInfo about(path);
                if (!about.exists()) return {};
                const auto kept = QDir(logFolder).absoluteFilePath(u"crashed-%1.log"_s.arg(about.lastModified().toString(u"yyyyMMdd-HHmmss"_s)));
                QFile::remove(kept);
                const bool moved = QFile::rename(path, kept);
                keepNewest(logFolder, u"crashed-*.log"_s, 5);
                return moved ? kept : QString();
            }

            void mark() const {
                QFile marker(m_marker);
                if (!openEmpty(marker)) return;
                marker.write(u"pid=%1 version=%2 started=%3\n"_s.arg(QCoreApplication::applicationPid())
                                 .arg(QStringLiteral(FENOSA_VERSION), QDateTime::currentDateTime().toString(Qt::ISODate)).toUtf8());
            }

            Stage m_stage = Stage::Early;
            RotatingFile m_file;
            QString m_marker; // exists while a session runs
            QByteArrayList m_early;
            bool m_earlyLost = false;
        };

        // Never destroyed: other static objects may still log when the program ends.
        Journal &journal() {
            static auto *const instance = new Journal;
            return *instance;
        }

        void takeQtMessage(QtMsgType type, const QMessageLogContext &context, const QString &message) {
            const auto level = type == QtFatalMsg      ? Level::Fatal
                               : type == QtCriticalMsg ? Level::Error
                               : type == QtWarningMsg  ? Level::Warn
                               : type == QtInfoMsg     ? Level::Info
                                                       : Level::Debug;
            QString text = message;
            if (context.category != nullptr && qstrcmp(context.category, "default") != 0) {
                text = u'[' + QString::fromUtf8(context.category) + u"] "_s + text;
            }
            if (type == QtFatalMsg) {
                // Most often a widget made by the program without windows.
                const auto *app = QCoreApplication::instance();
                if (app != nullptr && !app->inherits("QApplication")) text.prepend(u"HEADLESS-WIDGET "_s);
            }
            Write(level, text, context.file, context.line);
            if (type == QtFatalMsg) FlushForCrash(); // Qt ends the process right after this
        }
    }

    Level LevelFromString(const QString &name) {
        const auto wanted = name.trimmed().toLower();
        if (wanted == u"warning") return Level::Warn;
        if (wanted == u"panic") return Level::Fatal; // sing-box's word
        if (wanted == u"none") return Level::Off;
        const auto *found = std::find_if(std::begin(levels), std::end(levels), [&](const LevelInfo &level) { return wanted == QLatin1StringView(level.name); });
        return found == std::end(levels) ? Level::Debug : static_cast<Level>(found - std::begin(levels));
    }

    QString LevelToString(Level level) {
        return QString::fromLatin1(info(level).name);
    }

    void SetLevel(Level level) {
        journal().least = level;
    }

    Level GetLevel() {
        return journal().least;
    }

    bool IsEnabled(Level level) {
        return level >= GetLevel();
    }

    void Write(Level level, const QString &message, const char *file, int line) {
        if (IsEnabled(level) || journal().standardError.takes(level)) journal().write(level, body(level, message, file, line), level >= Level::Warn);
    }

    void WriteUserLog(const QString &message) {
        for (const auto part : QStringView(message).split(u'\n')) {
            if (const auto line = part.trimmed(); !line.isEmpty()) journal().write(Level::Info, body(Level::Info, u"[ui] "_s + line), false);
        }
    }

    void InstallQtMessageHandler() {
        qInstallMessageHandler(takeQtMessage);
    }

    void EnableStdSink(Level least) {
        journal().standardError.least = least;
    }

    void SetStdFormat(StdFormat format) {
        journal().standardError.format = format;
    }

    void Init(const QString &dataFolder) {
        journal().start(dataFolder);
    }

    void Shutdown() {
        journal().end();
    }

    bool PreviousSessionCrashed() {
        return journal().crashed;
    }

    QString PreviousSessionLogPath() {
        return journal().crashedLog;
    }

    QString LogDir() {
        return journal().logFolder;
    }

    QString CrashDir() {
        return journal().crashFolder;
    }

    QStringList LogFiles() {
        return journal().files();
    }

    QStringList RecentLines(int most) {
        const QMutexLocker lock(&journal().mutex);
        const auto &recent = journal().recent;
        QStringList lines;
        for (int i = (most > 0 ? std::min(most, recent.size()) : recent.size()) - 1; i >= 0; --i) lines << QString::fromUtf8(recent.fromEnd(i));
        return lines;
    }

    int RecentLinesRaw(const QByteArray **lines, int most) {
        const auto &recent = journal().recent;
        const int count = std::clamp(most, 0, recent.size());
        for (int i = 0; i < count; ++i) lines[i] = &recent.fromEnd(count - 1 - i);
        return count;
    }

    void FlushForCrash() {
        journal().flushForCrash();
    }

#ifdef Q_OS_WIN
    const wchar_t *CrashDirNative() {
        return journal().nativeCrashFolder.c_str();
    }
#endif
}
