// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"
#include "include/ui/fenosa/Widgets.h"

#include <QList>
#include <QWidget>

class QLabel;
class QLineEdit;
class QStackedLayout;

namespace Fenosa {
    class ServerList;

    // The large card: which server, in what state, and the one button that matters.
    class Hero final : public QWidget {
        Q_OBJECT

    public:
        explicit Hero(Backend *backend, QWidget *parent = nullptr);
        QSize sizeHint() const override { return {400, 600}; }

    protected:
        void paintEvent(QPaintEvent *event) override;
        void resizeEvent(QResizeEvent *event) override;
        bool event(QEvent *event) override;

    private:
        void sync();
        void layoutControls();
        void press();
        void addTraffic(double down, double up);
        QRectF trafficRect() const;

        struct Words {
            Glyph glyph = Glyph::Info;
            QColor ink;
            QString state;
            QString title;
            QString meta;
        };
        Words words() const;

        Backend *m_backend;
        bool m_showDetails = false;
        PowerButton *m_power;
        QWidget *m_modes;
        Toggle *m_proxy;
        Toggle *m_tun;
        PillButton *m_fix;
        PillButton *m_fastest;
        QList<double> m_down;
        QList<double> m_up;
        Status m_status;
        QRectF m_metaRect;
        QString m_metaFull;
    };

    // The shown subscription: name, where it comes from, how much is left. Opens the switcher.
    class SubscriptionButton final : public QAbstractButton {
        Q_OBJECT

    public:
        explicit SubscriptionButton(QWidget *parent = nullptr);
        void show(const Subscription &subscription);
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return {92, sizeHint().height()}; }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        QString details() const;
        Subscription m_subscription;
    };

    // First run: nothing to choose from yet.
    class Welcome final : public QWidget {
        Q_OBJECT

    public:
        explicit Welcome(Backend *backend, QWidget *parent = nullptr);

    protected:
        void paintEvent(QPaintEvent *event) override;
    };

    class Home final : public QWidget {
        Q_OBJECT

    public:
        explicit Home(Backend *backend, QWidget *parent = nullptr);
        void focusSearch();
        QWidget *subscriptionControls() const { return m_controls; }

    protected:
        void resizeEvent(QResizeEvent *event) override;

    private:
        void syncSubscriptions();
        void syncServers();
        void syncStatus();
        void syncTest();
        void syncListTools();
        void openSwitcher();
        void openSortMenu();
        void applySort(bool byDownload);
        void openSubscriptionMenu();

        Backend *m_backend;
        QStackedLayout *m_stack;
        QWidget *m_controls;
        SubscriptionButton *m_subscription;
        GlyphButton *m_more;
        Hero *m_hero;
        ActionTile *m_refresh;
        ActionTile *m_latency;
        ActionTile *m_speed;
        QLabel *m_count;
        QLineEdit *m_search;
        GlyphButton *m_sort;
        ServerList *m_list;
        int m_shownSubscription = -1;
        bool m_updating = false;
        Test::Kind m_lastTest = Test::Kind::None;
        QString m_lastLatency;
    };
} // namespace Fenosa
