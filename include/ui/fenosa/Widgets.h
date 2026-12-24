// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"
#include "include/ui/fenosa/Style.h"

#include <QAbstractButton>
#include <QVariantAnimation>
#include <QWidget>

class QLabel;
class QMenu;
class QTimer;

namespace Fenosa {
    // A flat button with a glyph, for toolbars.
    class GlyphButton final : public QAbstractButton {
        Q_OBJECT

    public:
        GlyphButton(Glyph glyph, const QString &name, QWidget *parent = nullptr);
        QSize sizeHint() const override { return {38, 38}; }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        Glyph m_glyph;
    };

    // Glyph and text; "primary" fills it with the accent.
    class PillButton final : public QAbstractButton {
        Q_OBJECT

    public:
        PillButton(Glyph glyph, const QString &text, bool primary = false, QWidget *parent = nullptr);
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        Glyph m_glyph;
        bool m_primary;
    };

    class NavButton final : public QAbstractButton {
        Q_OBJECT

    public:
        NavButton(Glyph glyph, const QString &text, QWidget *parent = nullptr);
        void setCompact(bool compact);
        QSize sizeHint() const override { return {m_compact ? 48 : 184, 44}; }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        Glyph m_glyph;
        bool m_compact = false;
    };

    class Toggle final : public QAbstractButton {
        Q_OBJECT

    public:
        explicit Toggle(const QString &name, QWidget *parent = nullptr);
        QSize sizeHint() const override { return {48, 30}; }
        // A value from the engine: no signal, no slide.
        void settle(bool on);

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        QVariantAnimation m_slide;
        qreal m_at = 0;
    };

    // Two to four choices, one of them on.
    class Segments final : public QWidget {
        Q_OBJECT

    public:
        struct Item {
            Glyph glyph;
            QString text;
            QString tip;
        };

        Segments(const QList<Item> &items, const QString &name, bool glyphsOnly = false, QWidget *parent = nullptr);
        int current() const { return m_current; }
        void setCurrent(int index);
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override { return sizeHint(); }

    signals:
        void picked(int index);

    protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void leaveEvent(QEvent *event) override;
        void keyPressEvent(QKeyEvent *event) override;
        bool event(QEvent *event) override;

    private:
        qreal itemWidth(int index) const;
        QRectF itemRect(int index) const;
        int itemAt(const QPointF &pos) const;
        void announce();

        QList<Item> m_items;
        bool m_glyphsOnly;
        int m_current = 0;
        int m_hover = -1;
        QVariantAnimation m_slide;
        qreal m_from = 0;
        qreal m_at = 1;
        int m_previous = 0;
    };

    // Server toolbar action with inline test progress.
    class ActionTile final : public QAbstractButton {
        Q_OBJECT

    public:
        ActionTile(Glyph glyph, const QString &title, QWidget *parent = nullptr);
        void setDetail(const QString &detail);
        // While running the tile stops the work. total 0: no known length.
        void setRunning(const QString &title, const QString &detail, int done, int total);
        void setIdle();
        bool running() const { return m_running; }
        QSize sizeHint() const override { return {36, 36}; }
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent *event) override;
        void showEvent(QShowEvent *event) override;
        void hideEvent(QHideEvent *event) override;

    private:
        void syncTimer();

        Glyph m_glyph;
        QString m_title;
        bool m_running = false;
        int m_done = 0;
        int m_total = 0;
        qreal m_phase = 0;
        QTimer *m_timer;
    };

    // The round power button: red without a connection, a turning arc while something is in progress, green when the server answered,
    // yellow when it does not.
    class PowerButton final : public QAbstractButton {
        Q_OBJECT

    public:
        enum class Look { Off, Busy, On, Doubt };

        explicit PowerButton(QWidget *parent = nullptr);
        void setLook(Look look);
        QSize sizeHint() const override { return {160, 160}; }

    protected:
        void paintEvent(QPaintEvent *event) override;
        void showEvent(QShowEvent *event) override;
        void hideEvent(QHideEvent *event) override;
        bool hitButton(const QPoint &pos) const override;

    private:
        void syncTimer();

        Look m_look = Look::Off;
        Look m_before = Look::Off;
        QVariantAnimation m_light;
        qreal m_lit = 1; // how far m_look has taken over from m_before
        qreal m_turn = 0;
        QTimer *m_timer;
    };

    // A line that floats over the page and leaves by itself.
    class Toast final : public QWidget {
        Q_OBJECT

    public:
        explicit Toast(QWidget *parent);
        void say(const QString &text, Tone tone);

    protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        bool eventFilter(QObject *watched, QEvent *event) override;

    private:
        void place();

        QString m_text;
        Tone m_tone = Tone::Neutral;
        QTimer *m_timer;
    };

    QLabel *makeLabel(const QString &text, const char *role = nullptr, QWidget *parent = nullptr);
    QMenu *makeMenu(QWidget *parent);
    QColor toneColor(Tone tone);
    // Only for focus that came from the keyboard.
    void focusRing(QPainter &p, const QWidget *widget, const QRectF &rect, qreal radius);

    // A country's flag for an emoji flag: Windows has no flag glyphs, so the common ones are drawn here.
    void drawFlag(QPainter &p, const QString &flag, const QRectF &rect);
    // Two letters behind an emoji flag, e.g. "DE".
    QString flagCode(const QString &flag);
} // namespace Fenosa
