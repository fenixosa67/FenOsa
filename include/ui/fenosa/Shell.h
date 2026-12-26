// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"

#include <QWidget>

class QButtonGroup;
class QBoxLayout;
class QStackedWidget;

namespace Fenosa {
    class Home;
    class NavButton;
    class Toast;

    // What the window shows: the pages, and the rail that leads to them.
    class Shell final : public QWidget {
        Q_OBJECT

    public:
        enum Page { Connection, ViaVpn, Bypass, Shields };

        explicit Shell(Backend *backend, QWidget *parent = nullptr);
        void open(Page page);
        Page page() const { return m_page; }
        Home *home() const { return m_home; }
        // While it runs, the button for updates says so and waits.
        void showUpdateCheck(bool isRunning);

    signals:
        void pageChanged(int page);
        void updateAsked();

    protected:
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        void showEvent(QShowEvent *event) override;
#endif
        void resizeEvent(QResizeEvent *event) override;

    private:
        void selectScheme(int index);
        void dress();
        QWidget *pageAt(Page page);
        void fold();

        Backend *m_backend;
        QWidget *m_content;
        QWidget *m_rail;
        QStackedWidget *m_pages;
        QButtonGroup *m_nav;
        QList<NavButton *> m_buttons;
        NavButton *m_update;
        QWidget *m_settings;
        QBoxLayout *m_settingsLayout;
        QBoxLayout *m_appearance;
        QButtonGroup *m_scheme;
        Home *m_home = nullptr;
        QWidget *m_lazy[4] = {};
        Toast *m_toast;
        Page m_page = Connection;
    };
} // namespace Fenosa
