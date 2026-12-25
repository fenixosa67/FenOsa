// FenOsa · 2026-12-22 · GPL-3.0
#include "include/startup/Desktop.h"

#include <QApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFontDatabase>
#include <QOperatingSystemVersion>
#include <QSessionManager>

#include <utility>

#include "include/database/DatabaseManager.h"
#include "include/base/Base.h"
#include "include/base/Log.h"
#include "include/base/Notice.h"
#include "include/startup/CommandLine.h"
#include "include/startup/InstanceChannel.h"
#include "include/sys/HostPresence.hpp"

#ifdef Q_OS_WIN
#include <3rdparty/WinCommander.hpp>
#include "include/sys/CoreElevation.hpp"
#include "include/sys/windows/eventHandler.h"
#include "include/sys/windows/guihelper.h"
#endif
#ifdef Q_OS_MACOS
#include <QFileOpenEvent>
#endif

namespace Fenosa {
#ifdef Q_OS_MACOS
    namespace {
        class OpenEvents : public QObject {
        public:
            OpenEvents(QObject *parent, LaunchInbox &inbox) : QObject(parent), m_inbox(inbox) {}

        protected:
            bool eventFilter(QObject *, QEvent *event) override {
                if (event->type() != QEvent::FileOpen) return false;
                const auto *open = static_cast<QFileOpenEvent *>(event);
                auto request = LaunchRequest::fromLine(open->url().toString());
                if (request.isEmpty() && !open->file().isEmpty()) request.files << open->file();
                m_inbox.put(request);
                return !request.isEmpty();
            }

        private:
            LaunchInbox &m_inbox;
        };
    } // namespace
#endif

    void collectOpenEvents([[maybe_unused]] QApplication &app, [[maybe_unused]] LaunchInbox &inbox) {
#ifdef Q_OS_MACOS
        app.installEventFilter(new OpenEvents(&app, inbox));
#endif
    }

    void useBundledEmoji() {
#if !defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        QString font = QStringLiteral(":/font/notoEmoji");
#ifdef Q_OS_WIN
        // Windows draws the coloured glyphs of Noto since 11 22H2. Before that Twemoji has to do.
        if (QOperatingSystemVersion::current() < QOperatingSystemVersion::Windows11_22H2) font = QStringLiteral(":/font/Twemoji");
#endif
        if (const int id = QFontDatabase::addApplicationFont(font); id >= 0) {
            QFontDatabase::setApplicationEmojiFontFamilies(QFontDatabase::applicationFontFamilies(id));
        } else {
            qWarning() << "The emoji font could not be loaded:" << font;
        }
#endif
    }

    void onSessionEnd([[maybe_unused]] QApplication &app, [[maybe_unused]] std::function<void()> stop) {
#if defined(Q_OS_WIN)
        app.installNativeEventFilter(new SessionEndFilter(std::move(stop)));
#elif defined(Q_OS_MACOS)
        QObject::connect(&app, &QGuiApplication::commitDataRequest, &app, [stop = std::move(stop)](QSessionManager &) { stop(); });
#endif
    }

    void tellAboutHeadlessCopy() {
        const auto other = Sys::HostPresence::OtherHeadless();
        if (!other) return;
        const auto text = QCoreApplication::translate("GuiStartup", "A background Feno (PID %1) is running on this computer (data directory: %2). "
                                                                    "Tun mode is unavailable here while it runs; stop it or use fenosactl.")
                              .arg(QString::number(other->pid), QDir::toNativeSeparators(other->dataDir));
        LogForUser(QStringLiteral("[Warn] ") + text);
        // Started into the tray, nobody is there to read a notice; switching TUN on explains itself anyway.
        if (Configs::dataManager->settingsRepo->flag_tray) return;
        PostNotice({NoticeLevel::Warning, QCoreApplication::translate("GuiStartup", "Feno is running in the background"), text});
    }

#ifdef Q_OS_WIN
    namespace {
        // A copy started a moment ago may still be writing its request to us.
        constexpr int kLateRequestsMs = 200;

        bool startAsAdministrator(InstanceChannel &channel, LaunchInbox &inbox, const CommandLine &commandLine) {
            const QDeadlineTimer late(kLateRequestsMs);
            while (!late.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            // Closed while Windows asks the user: whoever starts now has to wait for the copy that stays.
            channel.close();
            const auto waiting = inbox.takeAll();
            auto arguments = commandLine.options;
            arguments << QStringLiteral("-wait_pid=%1").arg(QCoreApplication::applicationPid());
            arguments << waiting.links << waiting.files;
            if (WinCommander::runProcessElevated(QCoreApplication::applicationFilePath(), arguments, {}, 1, false) == 0) return true;
            if (!channel.open()) LOG_WARN("The channel for other copies could not be opened again: " + channel.error());
            inbox.put(waiting);
            return false;
        }
    } // namespace

    bool continueAsAdministrator(InstanceChannel &channel, LaunchInbox &inbox, const CommandLine &commandLine) {
        namespace Elevation = Sys::CoreElevation;
        const auto &settings = Configs::dataManager->settingsRepo;
        // Always asked here: other threads read the answer it remembers.
        Elevation::Renew();
        const auto status = Elevation::CurrentStatus();
        const bool administrator = Windows_IsInAdmin();
        if (settings->windows_set_admin && !administrator && !settings->disable_run_admin) {
            // Saved first: if the user refuses, the next start does not ask again.
            settings->windows_set_admin = false;
            settings->Save();
            // One permission for the core is enough, and then no start asks anything. If it has no effect, the window says so when
            // somebody connects.
            if (status == Elevation::Status::Granted) return false;
            if (!Elevation::CanGrant()) return startAsAdministrator(channel, inbox, commandLine);
            const int code = Elevation::Grant();
            const QString result = "Rights for the core: " + Elevation::ResultText(code);
            if (code == Elevation::HelperOk || code == -1) LOG_INFO(result);
            else LOG_WARN(result);
            return false;
        }
        if (settings->windows_set_admin != administrator) {
            settings->windows_set_admin = administrator;
            settings->Save();
        }
        return false;
    }
#endif
} // namespace Fenosa
