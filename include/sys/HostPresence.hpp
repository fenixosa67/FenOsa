// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// The sign that a FenOsa without a window runs on this computer, no matter which user started it and where it keeps its data. An app
// with a window that sees the sign leaves Tun and updates of the same installation alone. The sign cannot outlive its process:
// it is a locked file on Linux and macOS and a piece of shared memory on Windows.
namespace Sys::HostPresence {
    // What the sign says about its process.
    struct Holder {
        qint64 pid = 0; // 0: there is a process, but it has not written anything readable yet
        QString installDir;
        QString dataDir;
        QString version;
        qint64 started = 0; // seconds since 1970

        static Holder self(const QString &dataDir);
        static Holder fromJson(const QByteArray &json);
        [[nodiscard]] QByteArray toJson() const;
        [[nodiscard]] QString named() const; // for the log: "PID 12, data dir /x"
    };

    // Puts up the sign of this process until it ends. False when another process has done so already or no place for the sign works;
    // the log says why. Main thread.
    bool Publish(const QString &dataDir);

    // The other process that has put up the sign. Does not wait for anything.
    std::optional<Holder> OtherHeadless();
}
