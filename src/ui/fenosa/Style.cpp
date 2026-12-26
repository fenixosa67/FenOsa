// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Style.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontDatabase>
#include <QFontInfo>
#include <QHash>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace Fenosa {
    namespace {
        bool g_animations = true;

        QString tr(const char *text) { return QCoreApplication::translate("Fenosa", text); }

        Palette darkPalette() {
            Palette c;
            c.dark = true;
            c.window = QColor("#090e16");
            c.side = QColor("#0c121c");
            c.surface = QColor("#101823");
            c.raised = QColor("#192536");
            c.hover = QColor("#203148");
            c.stroke = QColor("#253446");
            c.strokeStrong = QColor("#435873");
            c.text = QColor("#f3f5ff");
            c.muted = QColor("#afbad1");
            c.faint = QColor("#919fbc");
            c.accent = QColor("#1464d9");
            c.accentText = QColor("#78c5ff");
            c.onAccent = QColor("#ffffff");
            c.accentSoft = QColor("#11325a");
            c.good = QColor("#67ceff");
            c.fair = QColor("#f4c56d");
            c.slow = QColor("#ffaa78");
            c.bad = QColor("#ff929d");
            c.heart = QColor("#399fff");
            c.linked = QColor("#60c6ff");
            return c;
        }

        Palette lightPalette() {
            Palette c;
            c.dark = false;
            c.window = QColor("#f3f7ff");
            c.side = QColor("#eaf1ff");
            c.surface = QColor("#ffffff");
            c.raised = QColor("#edf4ff");
            c.hover = QColor("#dfeaff");
            c.stroke = QColor("#dee4f2");
            c.strokeStrong = QColor("#bac5dd");
            c.text = QColor("#182039");
            c.muted = QColor("#52607b");
            c.faint = QColor("#66728c");
            c.accent = QColor("#1256dd");
            c.accentText = QColor("#104fca");
            c.onAccent = QColor("#ffffff");
            c.accentSoft = QColor("#dceaff");
            c.good = QColor("#2062af");
            c.fair = QColor("#905d09");
            c.slow = QColor("#b14a13");
            c.bad = QColor("#c12f49");
            c.heart = QColor("#165ee6");
            c.linked = QColor("#155bca");
            return c;
        }

        // 24×24, round caps. Original artwork.
        struct Art {
            const char *line;
            const char *fill;
        };

        Art artOf(Glyph glyph) {
            switch (glyph) {
                case Glyph::Power: return {"M12 3.5V11.5 M7.2 6.6A7.6 7.6 0 1 0 16.8 6.6", nullptr};
                case Glyph::Plug: return {"M9 3.5V8 M15 3.5V8 M6.5 8H17.5V11.5A5.5 5.5 0 0 1 6.5 11.5Z M12 17V20.5", nullptr};
                case Glyph::Apps: return {"M4.5 6.5A2 2 0 0 1 6.5 4.5H8.5A2 2 0 0 1 10.5 6.5V8.5A2 2 0 0 1 8.5 10.5H6.5A2 2 0 0 1 4.5 8.5Z "
                                          "M13.5 6.5A2 2 0 0 1 15.5 4.5H17.5A2 2 0 0 1 19.5 6.5V8.5A2 2 0 0 1 17.5 10.5H15.5A2 2 0 0 1 13.5 8.5Z "
                                          "M4.5 15.5A2 2 0 0 1 6.5 13.5H8.5A2 2 0 0 1 10.5 15.5V17.5A2 2 0 0 1 8.5 19.5H6.5A2 2 0 0 1 4.5 17.5Z "
                                          "M16.5 13.5V19.5 M13.5 16.5H19.5", nullptr};
                case Glyph::Globe: return {"M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M4.4 9.5H19.6 M4.4 14.5H19.6 "
                                           "M12 4C9.6 6.2 8.6 9 8.6 12S9.6 17.8 12 20 M12 4C14.4 6.2 15.4 9 15.4 12S14.4 17.8 12 20", nullptr};
                case Glyph::Shield: return {"M12 3.5L18.8 6V11.4C18.8 15.6 16 18.8 12 20.5C8 18.8 5.2 15.6 5.2 11.4V6Z M9 11.9L11.2 14L15.2 9.9", nullptr};
                case Glyph::Sliders: return {"M4 7H13 M17.5 7H20 M4 17H6.5 M11 17H20 M17.4 7A2.2 2.2 0 1 1 13 7A2.2 2.2 0 1 1 17.4 7Z "
                                             "M11 17A2.2 2.2 0 1 1 6.6 17A2.2 2.2 0 1 1 11 17Z", nullptr};
                case Glyph::Refresh: return {"M19.4 10.2A7.6 7.6 0 0 0 5.6 8 M5.2 4.4V8.3H9.1 M4.6 13.8A7.6 7.6 0 0 0 18.4 16 M18.8 19.6V15.7H14.9", nullptr};
                case Glyph::Signal: return {nullptr, "M3.4 16A1.4 1.4 0 0 1 6.2 16V18.2A1.4 1.4 0 0 1 3.4 18.2Z M8.2 12.6A1.4 1.4 0 0 1 11 12.6V18.2A1.4 1.4 0 0 1 8.2 18.2Z "
                                                      "M13 9.2A1.4 1.4 0 0 1 15.8 9.2V18.2A1.4 1.4 0 0 1 13 18.2Z M17.8 5.8A1.4 1.4 0 0 1 20.6 5.8V18.2A1.4 1.4 0 0 1 17.8 18.2Z"};
                case Glyph::Gauge: return {"M5.6 18.2A8.5 8.5 0 1 1 18.4 18.2 M12 13.4L15.8 8.6 M13.4 13.6A1.4 1.4 0 1 1 10.6 13.6A1.4 1.4 0 1 1 13.4 13.6Z", nullptr};
                case Glyph::Plus: return {"M12 5V19 M5 12H19", nullptr};
                case Glyph::Heart: return {"M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z", nullptr};
                case Glyph::HeartFull: return {"M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z",
                                               "M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z"};
                case Glyph::Search: return {"M16.6 10.8A5.8 5.8 0 1 1 5 10.8A5.8 5.8 0 1 1 16.6 10.8Z M15.2 15.2L19.5 19.5", nullptr};
                case Glyph::Close: return {"M6.5 6.5L17.5 17.5 M17.5 6.5L6.5 17.5", nullptr};
                case Glyph::Down: return {"M7 10L12 15L17 10", nullptr};
                case Glyph::Check: return {"M5 12.6L10 17.4L19 7.4", nullptr};
                case Glyph::Sun: return {"M15.8 12A3.8 3.8 0 1 1 8.2 12A3.8 3.8 0 1 1 15.8 12Z M12 3.2V5 M12 19V20.8 M3.2 12H5 M19 12H20.8 "
                                         "M5.8 5.8L7 7 M17 17L18.2 18.2 M18.2 5.8L17 7 M7 17L5.8 18.2", nullptr};
                case Glyph::Moon: return {"M19.6 14.2A8 8 0 1 1 9.8 4.4A6.4 6.4 0 0 0 19.6 14.2Z", nullptr};
                case Glyph::Screen: return {"M4 6.5A1.5 1.5 0 0 1 5.5 5H18.5A1.5 1.5 0 0 1 20 6.5V14.5A1.5 1.5 0 0 1 18.5 16H5.5A1.5 1.5 0 0 1 4 14.5Z M9 19.5H15 M12 16V19.5", nullptr};
                case Glyph::Update: return {"M12 4.2V14.6 M7.6 10.3L12 14.7L16.4 10.3 M5 15.8V17.8A2 2 0 0 0 7 19.8H17A2 2 0 0 0 19 17.8V15.8", nullptr};
                case Glyph::ArrowDown: return {"M12 5V18.5 M6.5 13L12 18.5L17.5 13", nullptr};
                case Glyph::ArrowUp: return {"M12 19V5.5 M6.5 11L12 5.5L17.5 11", nullptr};
                case Glyph::Lock: return {"M6 12.5A2 2 0 0 1 8 10.5H16A2 2 0 0 1 18 12.5V17.5A2 2 0 0 1 16 19.5H8A2 2 0 0 1 6 17.5Z M8.6 10.5V8A3.4 3.4 0 0 1 15.4 8V10.5", nullptr};
                case Glyph::Trash: return {"M5 7H19 M9.5 7V4.8H14.5V7 M7 7L7.8 18A1.6 1.6 0 0 0 9.4 19.5H14.6A1.6 1.6 0 0 0 16.2 18L17 7 M10.4 10.6V15.8 M13.6 10.6V15.8", nullptr};
                case Glyph::Clock: return {"M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M12 7.5V12.2L15.2 14", nullptr};
                case Glyph::Key: return {"M12.4 11.6A4 4 0 1 1 6.8 6A4 4 0 1 1 12.4 11.6Z M12.4 11.6L19.5 18.7 M16.2 15.4L18.4 13.2", nullptr};
                case Glyph::Lan: return {"M9.5 4.5H14.5V9H9.5Z M4 15H9V19.5H4Z M15 15H20V19.5H15Z M12 9V12 M6.5 15V12H17.5V15", nullptr};
                case Glyph::Dice: return {"M5 7A2 2 0 0 1 7 5H17A2 2 0 0 1 19 7V17A2 2 0 0 1 17 19H7A2 2 0 0 1 5 17Z",
                                          "M10 9A1.2 1.2 0 1 1 7.6 9A1.2 1.2 0 1 1 10 9Z M13.2 12A1.2 1.2 0 1 1 10.8 12A1.2 1.2 0 1 1 13.2 12Z "
                                          "M16.4 15A1.2 1.2 0 1 1 14 15A1.2 1.2 0 1 1 16.4 15Z"};
                case Glyph::Block: return {"M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M6.4 6.4L17.6 17.6", nullptr};
                case Glyph::Bolt: return {"M13 3.5L6 13.2H11.4L10.6 20.5L18 10.6H12.4Z", nullptr};
                case Glyph::Sort: return {"M7.5 5V18.5 M4.5 15.5L7.5 18.5L10.5 15.5 M13.5 7H20 M13.5 12H18 M13.5 17H16", nullptr};
                case Glyph::Dots: return {nullptr, "M7.4 12A1.5 1.5 0 1 1 4.4 12A1.5 1.5 0 1 1 7.4 12Z M13.5 12A1.5 1.5 0 1 1 10.5 12A1.5 1.5 0 1 1 13.5 12Z "
                                                   "M19.6 12A1.5 1.5 0 1 1 16.6 12A1.5 1.5 0 1 1 19.6 12Z"};
                case Glyph::Folder: return {"M4 7.5A2 2 0 0 1 6 5.5H9.5L11.5 8H18A2 2 0 0 1 20 10V16.5A2 2 0 0 1 18 18.5H6A2 2 0 0 1 4 16.5Z", nullptr};
                case Glyph::Link: return {"M10.2 13.8A3.6 3.6 0 0 0 15.3 13.8L18.4 10.7A3.6 3.6 0 0 0 13.3 5.6L12 6.9 M13.8 10.2A3.6 3.6 0 0 0 8.7 10.2L5.6 13.3A3.6 3.6 0 0 0 10.7 18.4L12 17.1", nullptr};
                case Glyph::Warning: return {"M12 4.6L20.4 19H3.6Z M12 10V14", "M13 16.4A1 1 0 1 1 11 16.4A1 1 0 1 1 13 16.4Z"};
                case Glyph::Info: return {"M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M12 11.2V16", "M13.1 8.3A1.1 1.1 0 1 1 10.9 8.3A1.1 1.1 0 1 1 13.1 8.3Z"};
                case Glyph::Edit: return {"M5 19L5.8 15.4L15.6 5.6A1.9 1.9 0 0 1 18.4 8.4L8.6 18.2Z M13.8 7.4L16.6 10.2", nullptr};
                case Glyph::Device: return {"M6 6.5A1.5 1.5 0 0 1 7.5 5H16.5A1.5 1.5 0 0 1 18 6.5V14.5H6Z M3.5 17.5H20.5", nullptr};
                case Glyph::Back: return {"M11 6L5 12L11 18 M5 12H19", nullptr};
                case Glyph::Drop: return {"M12 4C15.4 8 17.4 10.9 17.4 13.9A5.4 5.4 0 0 1 6.6 13.9C6.6 10.9 8.6 8 12 4Z", nullptr};
            }
            return {nullptr, nullptr};
        }

        // The subset the artwork above uses: M L H V C S A Z, absolute.
        class PathReader {
            const char *s;

            void skip() {
                while (*s == ' ' || *s == ',') ++s;
            }

            bool number() {
                skip();
                return (*s >= '0' && *s <= '9') || *s == '-' || *s == '.';
            }

            qreal next() {
                skip();
                qreal sign = 1;
                if (*s == '-') {
                    sign = -1;
                    ++s;
                }
                qreal value = 0;
                while (*s >= '0' && *s <= '9') value = value * 10 + (*s++ - '0');
                if (*s == '.') {
                    ++s;
                    qreal unit = 0.1;
                    while (*s >= '0' && *s <= '9') {
                        value += (*s++ - '0') * unit;
                        unit /= 10;
                    }
                }
                return sign * value;
            }

            // Circular arcs only: rx == ry and no rotation.
            static void arc(QPainterPath &path, qreal r, bool large, bool sweep, QPointF to) {
                const QPointF from = path.currentPosition();
                const QPointF half = (to - from) / 2;
                const qreal d2 = half.x() * half.x() + half.y() * half.y();
                if (d2 <= 0) return;
                r = std::max(r, std::sqrt(d2));
                const qreal h = std::sqrt(std::max(0.0, r * r - d2) / d2) * (large == sweep ? -1 : 1);
                const QPointF center = from + half + QPointF(-half.y() * h, half.x() * h);
                const qreal a0 = std::atan2(from.y() - center.y(), from.x() - center.x());
                const qreal a1 = std::atan2(to.y() - center.y(), to.x() - center.x());
                qreal span = a1 - a0;
                if (sweep && span < 0) span += 2 * M_PI;
                if (!sweep && span > 0) span -= 2 * M_PI;
                path.arcTo(QRectF(center.x() - r, center.y() - r, 2 * r, 2 * r), -qRadiansToDegrees(a0), -qRadiansToDegrees(span));
            }

        public:
            explicit PathReader(const char *text) : s(text) {}

            QPainterPath read() {
                QPainterPath path;
                if (s == nullptr) return path;
                QPointF control;
                char command = 0;
                char before = 0;
                while (true) {
                    skip();
                    if (*s == 0) break;
                    if (!number()) command = *s++;
                    const QPointF at = path.currentPosition();
                    switch (command) {
                        case 'M': {
                            const qreal x = next();
                            path.moveTo(x, next());
                            break;
                        }
                        case 'L': {
                            const qreal x = next();
                            path.lineTo(x, next());
                            break;
                        }
                        case 'H': path.lineTo(next(), at.y()); break;
                        case 'V': path.lineTo(at.x(), next()); break;
                        case 'C':
                        case 'S': {
                            QPointF first = before == 'C' || before == 'S' ? 2 * at - control : at;
                            if (command == 'C') {
                                const qreal x = next();
                                first = {x, next()};
                            }
                            const qreal cx = next();
                            control = {cx, next()};
                            const qreal x = next();
                            path.cubicTo(first, control, {x, next()});
                            break;
                        }
                        case 'A': {
                            const qreal r = next();
                            next();
                            next();
                            const bool large = next() != 0;
                            const bool sweep = next() != 0;
                            const qreal x = next();
                            arc(path, r, large, sweep, {x, next()});
                            break;
                        }
                        case 'Z': path.closeSubpath(); break;
                        default: return path;
                    }
                    before = command;
                }
                return path;
            }
        };

        struct Paths {
            QPainterPath line;
            QPainterPath fill;
        };

        const Paths &pathsOf(Glyph glyph) {
            static QHash<int, Paths> cache;
            const int key = static_cast<int>(glyph);
            if (const auto it = cache.constFind(key); it != cache.cend()) return *it;
            const Art art = artOf(glyph);
            return *cache.insert(key, {PathReader(art.line).read(), PathReader(art.fill).read()});
        }

        QString family() {
            static const QString name = [] {
#if defined(Q_OS_WIN)
                for (const QString candidate : {"Segoe UI Variable Text", "Segoe UI"})
                    if (QFontDatabase::hasFamily(candidate)) return candidate;
#endif
                return QFontInfo(QFontDatabase::systemFont(QFontDatabase::GeneralFont)).family();
            }();
            return name;
        }

        QString displayFamily() {
            static const QString name = [] {
#if defined(Q_OS_WIN)
                if (const QString display = "Segoe UI Variable Display"; QFontDatabase::hasFamily(display)) return display;
#endif
                return family();
            }();
            return name;
        }
    } // namespace

    Theme::Theme() : m_colors(lightPalette()) {}

    Theme *Theme::instance() {
        static Theme theme;
        return &theme;
    }

    void Theme::setDark(bool dark) {
        if (dark == m_colors.dark) return;
        m_colors = dark ? darkPalette() : lightPalette();
        emit changed();
    }

    QFont font(qreal px, int weight, bool tabular) {
        QFont f(px >= 20 ? displayFamily() : family());
        f.setPixelSize(qRound(px));
        f.setWeight(static_cast<QFont::Weight>(weight));
        if (px >= 24) f.setLetterSpacing(QFont::AbsoluteSpacing, -0.012 * px);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        if (tabular) f.setFeature("tnum", 1);
#else
        Q_UNUSED(tabular)
#endif
        return f;
    }

    void drawContours(QPainter &p, int width, qreal horizon) {
        const auto &c = colors();
        p.save();
        p.setBrush(Qt::NoBrush);
        QLinearGradient ink(0, 0, 0, horizon);
        ink.setColorAt(0, alpha(c.accentText, c.dark ? 0.32 : 0.25));
        ink.setColorAt(1, alpha(c.accentText, 0));
        p.setPen(QPen(ink, 0.9));
        for (int y = -40; y < horizon + 40; y += 10) {
            QPainterPath contour;
            for (int x = 0; x <= width + 4; x += 4) {
                const double wave = 22 * std::sin(x * 0.025 + y * 0.012) + 10 * std::cos(x * 0.048 - y * 0.018)
                                    + 4 * std::sin(x * 0.092 + y * 0.025);
                if (x == 0) contour.moveTo(x, y + wave);
                else contour.lineTo(x, y + wave);
            }
            p.drawPath(contour);
        }
        p.restore();
    }

    void drawGlyph(QPainter &p, Glyph glyph, const QRectF &rect, const QColor &color, qreal stroke) {
        const auto &[line, fill] = pathsOf(glyph);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(rect.topLeft());
        p.scale(rect.width() / 24.0, rect.height() / 24.0);
        if (!fill.isEmpty()) p.fillPath(fill, color);
        if (!line.isEmpty()) {
            // stroke is in final pixels, whatever the glyph's size.
            QPen pen(color, stroke * 24.0 / rect.width(), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(line);
        }
        p.restore();
    }

    QPixmap glyphPixmap(Glyph glyph, int size, const QColor &color, qreal ratio, qreal stroke) {
        QPixmap pixmap(qCeil(size * ratio), qCeil(size * ratio));
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        drawGlyph(p, glyph, QRectF(0, 0, size, size), color, stroke);
        return pixmap;
    }

    QPainterPath wingMark(const QRectF &rect) {
        QPainterPath path;
        // Top feather with the spine, then two shorter feathers cut free of it.
        path.moveTo(0.06, 0.97);
        path.cubicTo(0.15, 0.72, 0.17, 0.52, 0.23, 0.31);
        path.cubicTo(0.29, 0.12, 0.40, 0.05, 0.58, 0.05);
        path.lineTo(0.98, 0.05);
        path.cubicTo(0.93, 0.20, 0.82, 0.29, 0.64, 0.29);
        path.lineTo(0.51, 0.29);
        path.cubicTo(0.43, 0.29, 0.39, 0.33, 0.37, 0.40);
        path.cubicTo(0.31, 0.62, 0.25, 0.85, 0.06, 0.97);
        path.closeSubpath();
        path.moveTo(0.43, 0.385);
        path.lineTo(0.84, 0.385);
        path.cubicTo(0.79, 0.53, 0.70, 0.60, 0.55, 0.60);
        path.lineTo(0.365, 0.60);
        path.cubicTo(0.385, 0.53, 0.405, 0.46, 0.43, 0.385);
        path.closeSubpath();
        path.moveTo(0.335, 0.69);
        path.lineTo(0.62, 0.69);
        path.cubicTo(0.56, 0.81, 0.45, 0.87, 0.24, 0.885);
        path.cubicTo(0.28, 0.83, 0.31, 0.76, 0.335, 0.69);
        path.closeSubpath();
        QTransform t;
        t.translate(rect.x(), rect.y());
        t.scale(rect.width(), rect.height());
        return t.map(path);
    }

    QBrush wingBrush(const QRectF &rect) {
        QLinearGradient g(rect.bottomLeft(), rect.topRight());
        if (colors().dark) {
            g.setColorAt(0, QColor("#a087ff"));
            g.setColorAt(1, QColor("#8fdcff"));
        } else {
            g.setColorAt(0, QColor("#7137df"));
            g.setColorAt(0.54, colors().accent);
            g.setColorAt(1, QColor("#2867e9"));
        }
        return g;
    }

    QColor mix(const QColor &a, const QColor &b, qreal t) {
        t = std::clamp(t, 0.0, 1.0);
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
    }

    QColor alpha(QColor color, qreal opacity) {
        color.setAlphaF(std::clamp(opacity, 0.0, 1.0));
        return color;
    }

    QString plural(qint64 n, const QString &one, const QString &few, const QString &many) {
        const qint64 tens = std::abs(n) % 100;
        const qint64 ones = tens % 10;
        const QString &word = tens > 10 && tens < 20 ? many : ones == 1 ? one : ones > 1 && ones < 5 ? few : many;
        return QStringLiteral("%1 %2").arg(QLocale().toString(n), word);
    }

    QString dataSize(qint64 bytes) {
        static const char *units[] = {QT_TRANSLATE_NOOP("Fenosa", "Б"), QT_TRANSLATE_NOOP("Fenosa", "КБ"), QT_TRANSLATE_NOOP("Fenosa", "МБ"),
                                      QT_TRANSLATE_NOOP("Fenosa", "ГБ"), QT_TRANSLATE_NOOP("Fenosa", "ТБ")};
        double value = static_cast<double>(std::max<qint64>(bytes, 0));
        int unit = 0;
        while (value >= 1024 && unit < 4) {
            value /= 1024;
            ++unit;
        }
        return QStringLiteral("%1 %2").arg(QLocale().toString(value, 'f', unit == 0 || value >= 100 ? 0 : 1), tr(units[unit]));
    }

    QString speedText(double bytesPerSecond) {
        return tr("%1/с").arg(dataSize(static_cast<qint64>(bytesPerSecond)));
    }

    QString agoText(qint64 unixSeconds) {
        if (unixSeconds <= 0) return tr("ещё не обновлялась");
        const qint64 minutes = (QDateTime::currentSecsSinceEpoch() - unixSeconds) / 60;
        if (minutes < 1) return tr("только что");
        if (minutes < 60) return tr("%1 назад").arg(plural(minutes, tr("минуту"), tr("минуты"), tr("минут")));
        if (minutes < 60 * 24) return tr("%1 назад").arg(plural(minutes / 60, tr("час"), tr("часа"), tr("часов")));
        return tr("%1 назад").arg(plural(minutes / 60 / 24, tr("день"), tr("дня"), tr("дней")));
    }

    bool animationsEnabled() { return g_animations; }

    void setAnimationsEnabled(bool enabled) {
        if (g_animations == enabled) return;
        g_animations = enabled;
        emit Theme::instance()->animationsChanged();
    }

    QString Theme::sheet() const {
        const auto &c = m_colors;
        QString s = QStringLiteral(R"(
#fenosa { background: %window; color: %text; }
#fenosaDialog { background: %surface; color: %text; }
#fenosa QWidget, #fenosaDialog QWidget { color: %text; font-family: "%family"; font-size: 14px; }
#fenosa QLabel, #fenosaDialog QLabel { background: transparent; border: 0; }
#fenosa QLabel#muted, #fenosaDialog QLabel#muted { color: %muted; font-size: 13px; }
#fenosa QLabel#faint, #fenosaDialog QLabel#faint { color: %faint; font-size: 12px; }
#fenosa QLabel#title { font-family: "%display"; font-size: 25px; font-weight: 600; }
#fenosa QLabel#heading, #fenosaDialog QLabel#heading { font-family: "%display"; font-size: 18px; font-weight: 600; }
#fenosa QLabel#strong, #fenosaDialog QLabel#strong { font-weight: 600; }
#fenosa QFrame#card, #fenosaDialog QFrame#card { background: %surface; border: 1px solid %stroke; border-radius: 14px; }

#fenosa QPushButton, #fenosaDialog QPushButton {
    background: %raised; color: %text; border: 1px solid %stroke; border-radius: 10px;
    padding: 8px 16px; min-height: 20px; font-weight: 500;
}
#fenosa QPushButton#disableAll { padding: 8px; }
#fenosa QPushButton:hover, #fenosaDialog QPushButton:hover { background: %hover; }
#fenosa QPushButton:pressed, #fenosaDialog QPushButton:pressed { background: %surface; }
#fenosa QPushButton:focus, #fenosaDialog QPushButton:focus { border: 1px solid %accent; }
#fenosa QPushButton:disabled, #fenosaDialog QPushButton:disabled { color: %faint; }
#fenosa QPushButton#primary, #fenosaDialog QPushButton#primary {
    background: %accent; color: %onAccent; border: 1px solid %accent; font-weight: 600;
}
#fenosa QPushButton#primary:hover, #fenosaDialog QPushButton#primary:hover { background: %accentHover; }
#fenosa QPushButton#primary:focus, #fenosaDialog QPushButton#primary:focus { border: 2px solid %text; padding: 7px 15px; }
#fenosa QPushButton#primary:disabled, #fenosaDialog QPushButton#primary:disabled {
    background: %raised; color: %faint; border: 1px solid %stroke;
}
#fenosa QPushButton#danger, #fenosaDialog QPushButton#danger { color: %bad; }
#fenosa QPushButton#choice, #fenosaDialog QPushButton#choice {
    background: %field; border: 1px solid %strokeStrong; text-align: left; padding: 8px 34px 8px 12px; font-weight: 400;
}
#fenosa QPushButton#choice:hover, #fenosaDialog QPushButton#choice:hover { border-color: %faint; }
#fenosa QPushButton#choice:focus, #fenosaDialog QPushButton#choice:focus { border-color: %accent; }

#fenosa QLineEdit, #fenosa QPlainTextEdit, #fenosaDialog QLineEdit, #fenosaDialog QPlainTextEdit {
    background: %field; color: %text; border: 1px solid %strokeStrong; border-radius: 10px; padding: 8px 12px;
    selection-background-color: %accent; selection-color: %onAccent; placeholder-text-color: %faint;
}
#fenosa QLineEdit:hover, #fenosaDialog QLineEdit:hover, #fenosa QPlainTextEdit:hover { border-color: %faint; }
#fenosa QLineEdit:focus, #fenosaDialog QLineEdit:focus, #fenosa QPlainTextEdit:focus { border-color: %accent; }

#fenosaDialog QTabWidget::pane { border: 1px solid %stroke; border-radius: 10px; background: %field; top: -1px; }
#fenosaDialog QTabBar::tab {
    background: %raised; color: %muted; border: 1px solid %strokeStrong; border-bottom: 0;
    border-top-left-radius: 8px; border-top-right-radius: 8px; padding: 8px 18px; margin-right: 2px;
}
#fenosaDialog QTabBar::tab:selected { background: %accent; color: %onAccent; border-color: %accent; }
#fenosaDialog QTabBar::tab:hover:!selected { background: %hover; color: %text; }

#fenosa QCheckBox, #fenosaDialog QCheckBox { spacing: 10px; background: transparent; }
#fenosaDialog QFrame#rule { background: %stroke; border: 0; margin-left: 14px; }
#fenosaDialog QSlider { background: transparent; min-height: 26px; }
#fenosaDialog QSlider::groove:horizontal { height: 6px; border-radius: 3px; background: %hover; }
#fenosaDialog QSlider::sub-page:horizontal { border-radius: 3px; background: %accent; }
#fenosaDialog QSlider::sub-page:horizontal:disabled { background: %strokeStrong; }
#fenosaDialog QSlider::handle:horizontal { width: 20px; margin: -7px 0; border-radius: 10px; background: %accent; border: 0; }
#fenosaDialog QSlider::handle:horizontal:disabled { background: %strokeStrong; }
#fenosaDialog QSlider::handle:horizontal:focus { border: 3px solid %accentSoft; }
#fenosaDialog QPushButton#step { padding: 0; min-height: 30px; max-height: 30px; min-width: 34px; max-width: 34px; font-size: 18px; border-radius: 9px; }
#fenosaDialog QLabel#amount { color: %accentText; font-weight: 600; }
#fenosaDialog QLabel#amount:disabled { color: %faint; }
#fenosa QCheckBox::indicator, #fenosaDialog QCheckBox::indicator,
#fenosa QListView::indicator, #fenosaDialog QListView::indicator {
    width: 18px; height: 18px; border-radius: 6px; border: 1px solid %strokeStrong; background: %field;
}
#fenosa QCheckBox::indicator:checked, #fenosaDialog QCheckBox::indicator:checked,
#fenosa QListView::indicator:checked, #fenosaDialog QListView::indicator:checked {
    background: %accent; border: 1px solid %accent; image: url(%check);
}
#fenosa QCheckBox:focus, #fenosaDialog QCheckBox:focus { color: %accentText; }

#fenosa QListWidget, #fenosaDialog QListWidget {
    background: %surface; border: 1px solid %stroke; border-radius: 14px; padding: 6px; outline: 0;
}
#fenosa QListWidget::item, #fenosaDialog QListWidget::item { border-radius: 9px; padding: 6px 10px; }
#fenosa QListWidget::item:hover, #fenosaDialog QListWidget::item:hover { background: %raised; }
#fenosa QListWidget::item:selected, #fenosaDialog QListWidget::item:selected { background: %accentSoft; color: %text; }

#fenosa QScrollArea, #fenosa QScrollArea > QWidget > QWidget, #fenosaDialog QScrollArea,
#fenosaDialog QScrollArea > QWidget > QWidget, #fenosa QListView#servers { background: transparent; border: 0; }
#fenosa QScrollBar:vertical, #fenosaDialog QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
#fenosa QScrollBar::handle:vertical, #fenosaDialog QScrollBar::handle:vertical {
    background: %strokeStrong; border-radius: 3px; min-height: 36px;
}
#fenosa QScrollBar::handle:vertical:hover, #fenosaDialog QScrollBar::handle:vertical:hover { background: %faint; }
#fenosa QScrollBar:horizontal, #fenosaDialog QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
#fenosa QScrollBar::handle:horizontal, #fenosaDialog QScrollBar::handle:horizontal {
    background: %strokeStrong; border-radius: 3px; min-width: 36px;
}
#fenosa QScrollBar::handle:horizontal:hover, #fenosaDialog QScrollBar::handle:horizontal:hover { background: %faint; }
#fenosa QScrollBar::add-line, #fenosa QScrollBar::sub-line, #fenosa QScrollBar::add-page, #fenosa QScrollBar::sub-page,
#fenosaDialog QScrollBar::add-line, #fenosaDialog QScrollBar::sub-line,
#fenosaDialog QScrollBar::add-page, #fenosaDialog QScrollBar::sub-page { background: transparent; height: 0; width: 0; }

#fenosaMenu { background: %surface; color: %text; border: 1px solid %strokeStrong; border-radius: 12px; padding: 6px; }
#fenosaMenu::item { padding: 9px 26px 9px 14px; border-radius: 8px; font-family: "%family"; font-size: 14px; }
#fenosaMenu::item:selected { background: %hover; }
#fenosaMenu::item:disabled { color: %faint; }
#fenosaMenu::separator { height: 1px; background: %stroke; margin: 6px 8px; }
QToolTip { background: %surface; color: %text; border: 1px solid %strokeStrong; padding: 5px 8px; }
)");
        const QList<QPair<QString, QString>> values = {
            {"%window", c.window.name()},
            {"%surface", c.surface.name()},
            {"%raised", c.raised.name()},
            {"%hover", c.hover.name()},
            {"%strokeStrong", c.strokeStrong.name()},
            {"%stroke", c.stroke.name()},
            {"%text", c.text.name()},
            {"%muted", c.muted.name()},
            {"%faint", c.faint.name()},
            {"%accentHover", mix(c.accent, c.dark ? QColor(Qt::white) : QColor(Qt::black), 0.12).name()},
            {"%accentSoft", c.accentSoft.name()},
            {"%accentText", c.accentText.name()},
            {"%accent", c.accent.name()},
            {"%onAccent", c.onAccent.name()},
            {"%bad", c.bad.name()},
            {"%field", (c.dark ? c.side : c.window).name()},
            {"%family", family()},
            {"%display", displayFamily()},
            {"%check", c.dark ? ":/fenosa/check-dark.png" : ":/fenosa/check-light.png"},
        };
        for (const auto &[key, value] : values) s.replace(key, value);
        return s;
    }
} // namespace Fenosa
