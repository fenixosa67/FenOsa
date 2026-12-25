// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QIcon>
#include <QMenu>
#include <QSystemTrayIcon>

namespace Fenosa {
    class EngineBackend;

    // The icon in the notification area, its menu, and the same picture on the taskbar.
    class Tray final : public QObject {
        Q_OBJECT

    public:
        Tray(EngineBackend *backend, QWidget *window);

        // Whether the window can go away and be found again through the icon.
        [[nodiscard]] bool isShown() const;
        // The user may not want an icon.
        void applySettings();
        void hide() { m_icon.hide(); }

    signals:
        void clicked();
        void showAsked();
        void updateAsked();
        void exitAsked();

    private:
        enum class Look { Off, Connecting, Running, Proxy, Tun };

        [[nodiscard]] Look look() const;
        // forTaskbar: in colour, and the user's own picture only if they want it there.
        [[nodiscard]] QIcon picture(Look look, bool forTaskbar) const;
        void refresh();
        void fillMenu();
        void addServers();
        void addCodes();

        EngineBackend *m_backend;
        QMenu m_menu;
        QSystemTrayIcon m_icon;
        int m_look = -1;
        QString m_tip;
    };
} // namespace Fenosa
