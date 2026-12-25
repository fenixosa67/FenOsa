// FenOsa · 2026-12-25 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Release.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>

#include <functional>
#include <memory>

class QTemporaryDir;

namespace Fenosa {
    class Question;

    // Finds a new version on GitHub, offers it and puts it in the place of this one. It looks by itself a few seconds after the start
    // and every six hours, and whenever the user asks.
    class Updates final : public QObject {
        Q_OBJECT

    public:
        // quit ends the program and says whether it really will.
        Updates(QWidget *window, std::function<bool()> quit);

        // The user wants to know, also that there is nothing new.
        void lookNow();

    signals:
        // While it looks for a version or downloads one.
        void busyChanged(bool busy);

    private:
        void look();
        void finish(const Release &found, const QString &problem);
        void offer(const Release &release);
        void download(const Release &release);
        void unpack(const std::shared_ptr<QTemporaryDir> &stage, const QString &target);
        void install(const std::shared_ptr<QTemporaryDir> &stage, const QString &target, const QString &shell);
        void setBusy(bool busy);
        void failed();

        QWidget *m_window;
        std::function<bool()> m_quit;
        QNetworkAccessManager m_network;
        QPointer<Question> m_question;
        bool m_isBusy = false;
        bool m_isInstalling = false; // from the first byte of the new version on
        bool m_isAsked = false;   // somebody waits for the answer
        bool m_wasOffered = false; // once is enough unless they ask
    };
} // namespace Fenosa
