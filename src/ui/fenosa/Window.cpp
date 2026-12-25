// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Window.h"

#include "include/base/App.h"
#include "include/base/Dialogs.h"
#include "include/base/Log.h"
#include "include/base/Notice.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/MarkersRepo.h"
#include "include/database/SettingsSchema.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitController.h"
#include "include/sys/AutoRun.hpp"
#include "include/sys/UrlScheme.hpp"
#include "include/ui/fenosa/DesktopShortcut.h"
#include "include/ui/fenosa/EngineBackend.h"
#include "include/ui/fenosa/Import.h"
#include "include/ui/fenosa/Question.h"
#include "include/ui/fenosa/Questions.h"
#include "include/ui/fenosa/Quit.h"
#include "include/ui/fenosa/Shell.h"
#include "include/ui/fenosa/Tray.h"
#include "include/ui/fenosa/Updates.h"

#ifdef Q_OS_WIN
#include "3rdparty/WinCommander.hpp"
#endif
#ifdef Q_OS_MACOS
#include "include/sys/macos/MacOS.h"
#endif

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QMenu>
#include <QMenuBar>
#include <QDir>
#include <QFileInfo>
#include <QMimeData>
#include <QProcess>
#include <QScreen>
#include <QTimer>

namespace Fenosa {
    namespace {
        Configs::SettingsRepo &settings() { return *Configs::dataManager->settingsRepo; }

        // The arguments of this run without what was meant for it alone.
        QStringList argumentsAgain() {
            auto arguments = CommandLine::parse(settings().argv).withoutRequest();
            if (!arguments.isEmpty()) arguments.removeFirst(); // the program itself
            arguments.removeAll(QStringLiteral("-tray"));
            arguments.removeAll(QStringLiteral("-flag_restart_tun_on"));
            return arguments;
        }
    }

    Window::Window() {
        mainwindow = this; // dialogs of the engine's code look for it
        setObjectName("fenosaWindow");
        setWindowTitle(QStringLiteral("Feno"));
        setMinimumSize(620, 560);
        setAcceptDrops(true);

        m_questions = new Questions(this, [this](Engine::ExitReason reason, bool unattended) { leave(reason, unattended); });
        m_backend = new EngineBackend(this);
        m_shell = new Shell(m_backend, this);
        setCentralWidget(m_shell);
        m_import = new Import(this, m_backend, [this] {
            ActivateWindow(this);
            m_shell->open(Shell::Connection);
        });
        m_tray = new Tray(m_backend, this);
        connect(m_tray, &Tray::clicked, this, &Window::toggle);
        connect(m_tray, &Tray::showAsked, this, [this] { ActivateWindow(this); });

        // On macOS this is the item of the application menu; elsewhere it has no place of its own.
        auto *quit = new QAction(tr("Выйти из Feno"), this);
        quit->setObjectName("quit");
        quit->setMenuRole(QAction::QuitRole);
        connect(quit, &QAction::triggered, this, [this] { leave(Engine::ExitReason::None, false); });
        connect(m_tray, &Tray::exitAsked, quit, &QAction::trigger);
        connect(new QuitKey(this), &QuitKey::pressed, quit, &QAction::trigger);

        m_updates = new Updates(this, [this] {
            leave(Engine::ExitReason::None, false);
            return Engine::host()->exitController()->exitInProgress();
        });
        connect(m_updates, &Updates::busyChanged, m_shell, &Shell::showUpdateCheck);
        connect(m_shell, &Shell::updateAsked, m_updates, &Updates::lookNow);
        connect(m_tray, &Tray::updateAsked, m_updates, &Updates::lookNow);
#ifdef Q_OS_MACOS
        // Both land in the menu with the name of the program, where Mac users look for them.
        auto *update = new QAction(tr("Проверить обновления…"), this);
        update->setMenuRole(QAction::ApplicationSpecificRole);
        connect(update, &QAction::triggered, m_updates, &Updates::lookNow);
        auto *menu = menuBar()->addMenu(QStringLiteral("Feno"));
        menu->addAction(update);
        menu->addAction(quit);
#endif

        restoreSize();
        listen();
    }

    Window::~Window() {
        Engine::host()->detachFrontEnd();
        SetUserLogSink({});
        SetWindowRequestSink({});
        mainwindow = nullptr;
    }

    void Window::start() {
        Engine::host()->init(m_questions, m_backend);
        AutoRun_FixTaskIfNeeded();
        AutoRun_MigrateIfNeeded();
        UrlScheme_RegisterIfNeeded();
        if (!settings().flag_tray) show();
        // Without an icon there would be no way to the window.
        else if (!m_tray->isShown()) showMinimized();
        DesktopShortcut::repair();
        if (isVisible() && !isMinimized()) QTimer::singleShot(700, this, &Window::offerShortcut);
#ifdef Q_OS_MACOS
        if (isVisible() && !isMinimized()) QTimer::singleShot(700, this, &Window::askToBeMoved);
#endif
    }

    void Window::offerShortcut() {
        auto &markers = *Configs::dataManager->markersRepo;
        if (!DesktopShortcut::isPossible() || markers.IsMarked(Configs::Markers::DesktopShortcutOffered)) return;
        // Something else is being asked, about a link that the program was opened with for instance. The next start is as good.
        if (!isVisible() || QApplication::activeModalWidget() != nullptr) return;
        for (const auto *other : QApplication::topLevelWidgets()) {
            if (other->isVisible() && qobject_cast<const QDialog *>(other) != nullptr) return;
        }
        if (DesktopShortcut::isInArchive()) {
            return tell(this, QStringLiteral("archive"), tr("Сначала распакуйте архив"),
                        tr("Feno открыта прямо из архива, поэтому Windows скоро удалит её файлы вместе с настройками.\n\n"
                           "Распакуйте архив в постоянную папку, например в «Документы», и запустите Feno.exe оттуда."));
        }
        markers.Mark(Configs::Markers::DesktopShortcutOffered);
        // The setup has asked an installed copy's user already.
        if (DesktopShortcut::exists() || UrlScheme_AutoRegisterByDefault()) return;
        const Question::Text text{
            .title = tr("Создать ярлык на рабочем столе?"),
            .body = tr("Feno будет открываться прямо с рабочего стола.\n\n"
                       "Сам файл Feno.exe не переносите: он работает только в своей папке. Её тоже не удаляйте:\n%1")
                        .arg(QDir::toNativeSeparators(QCoreApplication::applicationDirPath())),
            .yes = tr("Создать ярлык"),
            .no = tr("Не нужно"),
        };
        auto *question = new Question(this, text, [this](Question::Answer answer) {
            if (answer == Question::Answer::Yes) m_backend->setShield(ShieldItem::DesktopShortcut, true);
        });
        question->present();
    }

#ifdef Q_OS_MACOS
    // Opened right in the disk image, or in the downloads, from where macOS starts a copy in a place of its own. An update cannot be
    // written there, and the program is gone from the Dock together with the image.
    void Window::askToBeMoved() {
        const auto folder = QCoreApplication::applicationDirPath();
        const bool isInImage = folder.startsWith(QLatin1String("/Volumes/")) && !QFileInfo(folder + QStringLiteral("/../../..")).isWritable();
        if (!isInImage && !folder.contains(QLatin1String("/AppTranslocation/"))) return;
        if (!isVisible() || QApplication::activeModalWidget() != nullptr) return;
        tell(this, QStringLiteral("image"), tr("Перенесите Feno в «Программы»"),
             tr("Сейчас Feno открыта не из папки «Программы», поэтому не сможет обновляться.\n\n"
                "Закройте её, перетащите значок Feno в папку «Программы» и откройте оттуда."));
    }
#endif

    void Window::listen() {
        SetUserLogSink([](const QString &text) { Logging::WriteUserLog(text); });
        SetWindowRequestSink([this](WindowRequest message, const QStringList &) {
            runOnUiThread([this, message] {
                switch (message) {
                    case WindowRequest::RestartProgram: Engine::host()->exitController()->requestExit(Engine::ExitReason::Restart, false); break;
                    case WindowRequest::Raise: ActivateWindow(this); break;
                }
            });
        });

        auto *exit = Engine::host()->exitController();
        connect(exit, &Engine::ExitController::sessionPersisting, this, &Window::keepSize);
        connect(exit, &Engine::ExitController::coreShutDown, this, [this] {
            m_tray->hide();
            HideWindow(this);
        });
        // The computer is being shut down and will not wait for a proper exit.
        connect(qApp, &QGuiApplication::commitDataRequest, this, [this, exit] {
            keepSize();
            exit->persistSessionState();
        });

        auto *events = Engine::EngineEvents::instance();
        connect(events, &Engine::EngineEvents::settingsChanged, this, [this](const QStringList &keys) {
            if (Configs::SettingsSchema::EffectsOf(keys) & (Configs::SettingsSchema::Effect::UiTray | Configs::SettingsSchema::Effect::UiTrayIcon))
                m_tray->applySettings();
        });
        connect(events, &Engine::EngineEvents::subscriptionNewGroup, m_backend, &EngineBackend::showSubscription);

#ifdef Q_OS_MACOS
        // A click on the icon in the Dock makes the program active, and there may be no window to see. So does the start itself.
        QElapsedTimer sinceStart;
        sinceStart.start();
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this, sinceStart](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive && !isVisible() && sinceStart.elapsed() > 5000) ActivateWindow(this);
        });
#endif
    }

    // ---- Size ----

    void Window::restoreSize() {
        const auto room = screen()->availableSize() * 0.9;
        resize(QSize(1120, 780).boundedTo(room));
        // Refused when it was saved by another version of Qt; then only the size counts.
        if (restoreGeometry(QByteArray::fromBase64(settings().mainWindowGeometry.toLatin1()))) return;
        const auto size = settings().mw_size.split(u'x');
        if (size.size() != 2) return;
        if (const QSize saved(size[0].toInt(), size[1].toInt()); saved.width() > 0 && saved.height() > 0) resize(saved.boundedTo(room));
    }

    void Window::keepSize() const {
        settings().mainWindowGeometry = QString::fromLatin1(saveGeometry().toBase64());
        if (!isMaximized()) settings().mw_size = QStringLiteral("%1x%2").arg(width()).arg(height());
    }

    // ---- Showing and hiding ----

    void Window::toggle() {
        // The click on the icon has already taken the focus away from the window.
        constexpr int kStillActive = 350;
        const bool isInUse = isActiveWindow() || (m_sinceActive.isValid() && m_sinceActive.elapsed() <= kStillActive);
        if (isVisible() && !isMinimized() && isInUse) HideWindow(this);
        else ActivateWindow(this);
    }

    void Window::changeEvent(QEvent *event) {
        QMainWindow::changeEvent(event);
        if (event->type() != QEvent::ActivationChange) return;
        if (isActiveWindow()) m_sinceActive.invalidate();
        else m_sinceActive.start();
    }

    void Window::closeEvent(QCloseEvent *event) {
        event->ignore();
        const auto link = m_backend->status().link;
        const bool isConnected = link == Link::On || link == Link::Connecting;
#ifdef Q_OS_MACOS
        // The Dock brings the window back.
        if (isConnected || m_tray->isShown()) return hide();
#else
        if (m_tray->isShown()) return HideWindow(this);
        // Closing the window should not cut the connection, and without an icon the taskbar is the only way back.
        if (isConnected) return showMinimized();
#endif
        leave(Engine::ExitReason::None, false);
    }

#ifdef Q_OS_MACOS
    void Window::showEvent(QShowEvent *event) {
        QMainWindow::showEvent(event);
        // Hidden and not cleared: the Dock, Mission Control and VoiceOver still name the window by it.
        Mac_HideWindowTitle(winId());
    }
#endif

    // ---- From outside ----

    void Window::open(const LaunchRequest &request) { m_import->open(request); }

    void Window::dragEnterEvent(QDragEnterEvent *event) {
        if (Import::canTake(*event->mimeData())) event->acceptProposedAction();
    }

    void Window::dropEvent(QDropEvent *event) {
        event->acceptProposedAction();
        m_import->drop(*event->mimeData());
    }

    // ---- The end ----

    void Window::leave(Engine::ExitReason reason, bool unattended) {
        using Engine::ExitReason;
        auto *exit = Engine::host()->exitController();
        // It ends once. A second attempt would break off the first, which waits for the core and for the disk.
        if (settings().prepare_exit || exit->exitInProgress()) return;
        exit->setExitInProgress(true);
        // Before anything is stopped: a dialog with unsaved changes may ask to stay.
        if (!unattended && !closeDialogs()) return exit->setExitInProgress(false);

        const auto program = QCoreApplication::applicationFilePath();
        const auto folder = QCoreApplication::applicationDirPath();
        bool startAgain = reason != ExitReason::None;
        QStringList arguments;
        if (startAgain) {
            arguments = argumentsAgain();
            if (reason == ExitReason::RestartWithTun) arguments.append(QStringLiteral("-flag_restart_tun_on"));
            if (unattended && isHidden()) arguments.append(QStringLiteral("-tray"));
            // This copy holds the data folder until its process is gone.
            arguments.append(QStringLiteral("-wait_pid=%1").arg(QCoreApplication::applicationPid()));
        }
#ifdef Q_OS_WIN
        if (reason == ExitReason::RestartWithTun || reason == ExitReason::RestartElevated) {
            // First the question of Windows about the rights: after a "no" this copy simply goes on.
            if (WinCommander::runProcessElevated(program, arguments, folder, 1, false) != 0) {
                exit->setExitInProgress(false);
                m_backend->say(tr("Перезапуск с правами администратора отменён."));
                return;
            }
            startAgain = false;
        }
#endif
        Engine::host()->shutdown(!unattended);
        if (startAgain) {
            QDir::setCurrent(folder);
            QProcess::startDetached(program, arguments);
        }
        // Not quit(), which asks every window and gives up when one refuses.
        QCoreApplication::exit(0);
    }
} // namespace Fenosa
