// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/startup/CommandLine.h"

#include <QElapsedTimer>
#include <QMainWindow>

namespace Fenosa {
    class EngineBackend;
    class Import;
    class Questions;
    class Shell;
    class Tray;
    class Updates;

    // The window of the program, the only one. It lives as long as the program does and is hidden rather than closed.
    class Window final : public QMainWindow {
        Q_OBJECT

    public:
        // The engine has been created but does not work yet.
        Window();
        ~Window() override;

        // Begins to work with the engine, and shows itself unless the program was started into the tray.
        void start();
        // Links and files that the program was opened with.
        void open(const LaunchRequest &request);

    protected:
        void changeEvent(QEvent *event) override;
        void closeEvent(QCloseEvent *event) override;
        void dragEnterEvent(QDragEnterEvent *event) override;
        void dropEvent(QDropEvent *event) override;
#ifdef Q_OS_MACOS
        void showEvent(QShowEvent *event) override;
#endif

    private:
        void listen();
        // Once: a shortcut on the desktop of Windows.
        void offerShortcut();
#ifdef Q_OS_MACOS
        void askToBeMoved();
#endif
        void restoreSize();
        void keepSize() const;
        void toggle();
        // Ends the program or starts it anew. unattended: there is nobody to answer questions.
        void leave(Engine::ExitReason reason, bool unattended);

        EngineBackend *m_backend;
        Shell *m_shell;
        Questions *m_questions;
        Import *m_import;
        Tray *m_tray;
        Updates *m_updates;
        QElapsedTimer m_sinceActive; // since the window stopped being the active one
    };
} // namespace Fenosa
