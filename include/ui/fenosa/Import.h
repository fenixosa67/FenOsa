// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/startup/CommandLine.h"
#include "include/subscription/GroupUpdater.h"
#include "include/ui/fenosa/Question.h"

#include <QObject>
#include <QQueue>
#include <functional>

class QMimeData;

namespace Fenosa {
    class EngineBackend;

    // Links and files from outside: opened with the program, dropped on the window, or given to a second copy of it.
    // What a web page could have sent is asked about first, one question after another.
    class Import final : public QObject {
        Q_OBJECT

    public:
        // toFront shows the window with the page of servers.
        Import(QWidget *window, EngineBackend *backend, std::function<void()> toFront);

        void open(const LaunchRequest &request);

        static bool canTake(const QMimeData &dropped);
        void drop(const QMimeData &dropped);

    private:
        void link(const QString &link);
        void files(const QStringList &paths);
        void text(const QString &text, const QString &name = {});
        // False: this text is not a link to a subscription.
        bool subscription(const QString &text);

        void askAboutServers(const QString &link);
        void askAboutRules(const QString &encoded);
        void askAboutRemoteRules(const QString &link);
        void addServers(const QList<::Subscription::ImportFile> &files);

        // Makes the user's own list the one that is shown, because imports go there. A subscription would lose the servers
        // with its next update.
        bool showOwnServers();

        void ask(const Question::Text &question, std::function<void(bool option)> agreed);
        void askNext();

        struct Asked {
            Question::Text text;
            std::function<void(bool option)> agreed;
        };

        QWidget *m_window;
        EngineBackend *m_backend;
        std::function<void()> m_toFront;
        QQueue<Asked> m_questions;
        bool m_isAsking = false;
    };
} // namespace Fenosa
