// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QDir>
#include <QString>
#include <QStringList>

#include <functional>

namespace Fenosa {
    // What the user wants opened: our links, and files to import (absolute paths).
    struct LaunchRequest {
        QStringList links;
        QStringList files;

        [[nodiscard]] bool isEmpty() const { return links.isEmpty() && files.isEmpty(); }
        void add(const LaunchRequest &other);

        // The form in which one copy of the program passes it to another: a url per line. A file goes as a file:// url,
        // because its name may contain a line break.
        [[nodiscard]] QStringList toLines() const;
        // Anything that is neither our link nor a file gives an empty request.
        static LaunchRequest fromLine(const QString &line);

        bool operator==(const LaunchRequest &) const = default;
    };

    // The arguments of the program, sorted once at the start.
    struct CommandLine {
        QString program;
        // Everything with a dash, values included, in the given order: what a restart has to repeat.
        QStringList options;
        LaunchRequest request;

        // folder: where the program was started from. Relative paths mean files there.
        static CommandLine parse(const QStringList &arguments, const QDir &folder = QDir::current());

        // program and options, without the request: a restarted copy must not import the same files again.
        [[nodiscard]] QStringList withoutRequest() const { return QStringList{program} + options; }
    };

    // Requests come before there is a window to show them (a second copy, macOS events), or while the window still asks about
    // the previous one. They wait here in order. Main thread only.
    class LaunchInbox {
    public:
        using Receiver = std::function<void(const LaunchRequest &)>;

        void put(const LaunchRequest &request);
        // Hands over everything that waits, then every later request, one after another: the receiver may open a dialog.
        void deliverTo(Receiver receiver);
        // Takes back what waits, for handing it to another process.
        LaunchRequest takeAll();

    private:
        void deliver();

        LaunchRequest m_waiting;
        Receiver m_receiver;
        bool m_delivering = false;
    };
} // namespace Fenosa
