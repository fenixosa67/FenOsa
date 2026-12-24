// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// The program's own log: fenosa.log in the data folder, the last lines in memory for a crash report, and stderr on request.
// Any thread. The code behind it must not use qDebug() and the like: Qt's messages come back here.
namespace Logging {
    enum class Level { Trace, Debug, Info, Warn, Error, Fatal, Off };

    Level LevelFromString(const QString &name); // Debug for an unknown name
    QString LevelToString(Level level);

    // The least important level that gets into the file.
    void SetLevel(Level level);
    Level GetLevel();
    bool IsEnabled(Level level);

    void Write(Level level, const QString &message, const char *file = nullptr, int line = 0);
    // Lines the user sees in the window, as Info.
    void WriteUserLog(const QString &message);
    void InstallQtMessageHandler();

    // Copies lines from `least` up to stderr, whatever the level of the file is. Fatal ones always go there.
    void EnableStdSink(Level least);
    // Auto: with systemd's "<N>" priorities when stderr really is the journal.
    enum class StdFormat { Auto, Journal, Plain };
    void SetStdFormat(StdFormat format);

    // Opens the file. What was logged before waits in memory and follows the header.
    void Init(const QString &dataFolder);
    // A session that ends without this counts as crashed at the next start, and its log is put aside.
    void Shutdown();
    bool PreviousSessionCrashed();
    QString PreviousSessionLogPath();

    QString LogDir();
    QString CrashDir();
    QStringList LogFiles(); // of this session, oldest first, written out to the disk

    constexpr int MAX_RECENT_LINES = 400;
    QStringList RecentLines(int most = 0); // 0: all of them

    // For a crash handler: nothing is allocated, and a lock held by the crashed thread is not waited for.
    int RecentLinesRaw(const QByteArray **lines, int most);
    void FlushForCrash();
#ifdef Q_OS_WIN
    const wchar_t *CrashDirNative();
#endif
}

#define FENOSA_LOG(level, message) ::Logging::Write(::Logging::Level::level, (message), __FILE__, __LINE__)
#define LOG_TRACE(message) FENOSA_LOG(Trace, message)
#define LOG_DEBUG(message) FENOSA_LOG(Debug, message)
#define LOG_INFO(message) FENOSA_LOG(Info, message)
#define LOG_WARN(message) FENOSA_LOG(Warn, message)
#define LOG_ERROR(message) FENOSA_LOG(Error, message)
#define LOG_FATAL(message) FENOSA_LOG(Fatal, message)
