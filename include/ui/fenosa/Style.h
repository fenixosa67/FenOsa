// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QObject>
#include <QPainterPath>
#include <QString>

class QPainter;
class QWidget;

namespace Fenosa {
    // One set per scheme; every colour of the simple interface comes from here.
    struct Palette {
        bool dark = true;
        QColor window;       // behind the pages
        QColor side;         // navigation rail
        QColor surface;      // cards and rows
        QColor raised;       // controls lying on a card
        QColor hover;
        QColor stroke;
        QColor strokeStrong;
        QColor text;
        QColor muted;
        QColor faint;
        QColor accent;       // fills and marks
        QColor accentText;   // the accent as text, 4.5:1 on surface
        QColor onAccent;
        QColor accentSoft;   // selected rows, active navigation
        QColor good;
        QColor fair;
        QColor slow;
        QColor bad;
        QColor heart;
        QColor linked;       // «Подключено», beside the green button
    };

    enum class Glyph {
        Power, Plug, Apps, Globe, Shield, Sliders, Refresh, Signal, Gauge, Plus, Heart, HeartFull, Search, Close,
        Down, Check, Sun, Moon, Screen, ArrowDown, ArrowUp, Lock, Trash, Clock, Key, Lan, Dice, Block, Bolt,
        Sort, Dots, Folder, Link, Warning, Info, Edit, Device, Back, Drop,
        Update,
    };

    class Theme final : public QObject {
        Q_OBJECT

    public:
        static Theme *instance();

        const Palette &colors() const { return m_colors; }
        void setDark(bool dark);

        // For the shell and for the dialogs the simple interface opens.
        QString sheet() const;

    signals:
        void changed();
        void animationsChanged();

    private:
        Theme();
        Palette m_colors;
    };

    inline const Palette &colors() { return Theme::instance()->colors(); }

    // px, not pt: every metric of the interface is in device-independent pixels.
    QFont font(qreal px, int weight = QFont::Normal, bool tabular = false);

    void drawContours(QPainter &p, int width, qreal horizon);
    void drawGlyph(QPainter &p, Glyph glyph, const QRectF &rect, const QColor &color, qreal stroke = 1.7);
    QPixmap glyphPixmap(Glyph glyph, int size, const QColor &color, qreal ratio, qreal stroke = 1.7);

    // The FenOsa mark: a three-feather wing that reads as F. In a unit square, y down.
    QPainterPath wingMark(const QRectF &rect);
    QBrush wingBrush(const QRectF &rect);

    QColor mix(const QColor &a, const QColor &b, qreal t);
    QColor alpha(QColor color, qreal opacity);

    // Russian counting: 1 сервер, 2 сервера, 5 серверов.
    QString plural(qint64 n, const QString &one, const QString &few, const QString &many);
    QString dataSize(qint64 bytes);
    QString speedText(double bytesPerSecond);
    QString agoText(qint64 unixSeconds);

    bool animationsEnabled();
    void setAnimationsEnabled(bool enabled);
} // namespace Fenosa
