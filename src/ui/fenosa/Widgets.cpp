// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Widgets.h"

#include <QEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolTip>
#include <QtMath>

#include <algorithm>

namespace Fenosa {
    namespace {
        void prepare(QAbstractButton *button, const QString &name) {
            button->setAccessibleName(name);
            button->setCursor(Qt::PointingHandCursor);
            button->setFocusPolicy(Qt::StrongFocus);
            button->setAttribute(Qt::WA_Hover); // repaints on enter and leave
        }

        void finishOnDisable(QVariantAnimation &animation) {
            QObject::connect(Theme::instance(), &Theme::animationsChanged, &animation, [&animation] {
                if (!animationsEnabled() && animation.state() == QAbstractAnimation::Running)
                    animation.setCurrentTime(animation.duration());
            });
        }

        // Runs to `end` or jumps there when animations are off or nobody can see them.
        void slide(QVariantAnimation &animation, const QWidget *widget, qreal from, qreal end, int ms) {
            animation.stop();
            animation.setStartValue(from);
            animation.setEndValue(end);
            animation.setEasingCurve(QEasingCurve::OutCubic);
            animation.setDuration(animationsEnabled() && widget->isVisible() && !widget->window()->isMinimized() ? ms : 0);
            animation.start();
        }
    } // namespace

    QColor toneColor(Tone tone) {
        const auto &c = colors();
        return tone == Tone::Good ? c.good : tone == Tone::Bad ? c.bad : c.muted;
    }

    void focusRing(QPainter &p, const QWidget *widget, const QRectF &rect, qreal radius) {
        if (!widget->hasFocus() || !widget->window()->testAttribute(Qt::WA_KeyboardFocusChange)) return;
        p.setPen(QPen(colors().accent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect.adjusted(1, 1, -1, -1), radius, radius);
    }

    QLabel *makeLabel(const QString &text, const char *role, QWidget *parent) {
        auto *label = new QLabel(text, parent);
        label->setTextFormat(Qt::PlainText);
        if (role != nullptr) label->setObjectName(QLatin1String(role));
        return label;
    }

    QMenu *makeMenu(QWidget *parent) {
        auto *menu = new QMenu(parent);
        menu->setObjectName("fenosaMenu");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        // Rounded corners need a window without a background of its own.
        menu->setWindowFlag(Qt::FramelessWindowHint);
        menu->setWindowFlag(Qt::NoDropShadowWindowHint);
        menu->setAttribute(Qt::WA_TranslucentBackground);
        menu->setStyleSheet(Theme::instance()->sheet());
        return menu;
    }

    // ---- GlyphButton ----

    GlyphButton::GlyphButton(Glyph glyph, const QString &name, QWidget *parent) : QAbstractButton(parent), m_glyph(glyph) {
        prepare(this, name);
        setToolTip(name);
        setFixedSize(sizeHint());
    }

    void GlyphButton::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool hot = underMouse() && isEnabled();
        if (isChecked() || hot || isDown()) {
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked() ? c.accentSoft : isDown() ? c.raised : c.hover);
            p.drawRoundedRect(rect(), 11, 11);
        }
        const QColor ink = !isEnabled() ? c.faint : m_glyph == Glyph::Trash ? c.bad : isChecked() ? c.accentText : hot ? c.text : c.muted;
        drawGlyph(p, m_glyph, QRectF(width() / 2.0 - 10, height() / 2.0 - 10, 20, 20), ink);
        focusRing(p, this, rect(), 10);
    }

    // ---- PillButton ----

    PillButton::PillButton(Glyph glyph, const QString &text, bool primary, QWidget *parent)
        : QAbstractButton(parent), m_glyph(glyph), m_primary(primary) {
        prepare(this, text);
        setText(text);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }

    QSize PillButton::sizeHint() const {
        const QFontMetricsF fm(Fenosa::font(14, QFont::DemiBold));
        return {qCeil(fm.horizontalAdvance(text())) + 14 + 18 + 8 + 16, 38};
    }

    void PillButton::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool hot = underMouse() && isEnabled();
        QColor fill = m_primary ? c.accent : c.raised;
        QColor ink = m_primary ? c.onAccent : c.text;
        if (!isEnabled()) {
            fill = c.raised;
            ink = c.faint;
        } else if (m_primary && hot) {
            fill = mix(c.accent, c.dark ? QColor(Qt::white) : QColor(Qt::black), isDown() ? 0.02 : 0.14);
        } else if (hot) {
            fill = isDown() ? c.raised : c.hover;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(rect(), 11, 11);
        if (!m_primary) {
            p.setPen(QPen(c.stroke, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
        }
        drawGlyph(p, m_glyph, QRectF(14, height() / 2.0 - 9, 18, 18), m_primary || !isEnabled() ? ink : c.muted, 1.8);
        p.setPen(ink);
        p.setFont(Fenosa::font(14, QFont::DemiBold));
        p.drawText(QRectF(40, 0, width() - 48, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
        focusRing(p, this, m_primary ? QRectF(rect()).adjusted(2, 2, -2, -2) : QRectF(rect()), m_primary ? 8 : 10);
    }

    // ---- NavButton ----

    NavButton::NavButton(Glyph glyph, const QString &text, QWidget *parent) : QAbstractButton(parent), m_glyph(glyph) {
        prepare(this, text);
        setText(text);
        setCheckable(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void NavButton::setCompact(bool compact) {
        if (m_compact == compact) return;
        m_compact = compact;
        setToolTip(compact || !isCheckable() ? text() : QString());
        updateGeometry();
        update();
    }

    void NavButton::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (isChecked() || underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked() ? mix(c.accentSoft, c.accent, isDown() ? 0.13 : 0.04) : c.hover);
            p.drawRoundedRect(rect(), 12, 12);
        }
        const QColor ink = isChecked() ? c.accentText : underMouse() ? c.text : c.muted;
        const qreal x = m_compact ? width() / 2.0 - 10.5 : 13;
        drawGlyph(p, m_glyph, QRectF(x, height() / 2.0 - 10.5, 21, 21), ink, isChecked() ? 1.95 : 1.7);
        if (!m_compact) {
            p.setPen(ink);
            const QRect label(44, 0, width() - 50, height());
            int size = isCheckable() ? 15 : 14;
            p.setFont(Fenosa::font(size, isChecked() ? QFont::DemiBold : QFont::Medium));
            // Letters are not equally wide on all systems. A little smaller is better than cut off.
            while (size > 12 && p.fontMetrics().horizontalAdvance(text()) > label.width()) p.setFont(Fenosa::font(--size, p.font().weight()));
            p.drawText(label, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(text(), Qt::ElideRight, label.width()));
        }
        focusRing(p, this, rect(), 11);
    }

    // ---- Toggle ----

    Toggle::Toggle(const QString &name, QWidget *parent) : QAbstractButton(parent) {
        prepare(this, name);
        setCheckable(true);
        setFixedSize(sizeHint());
        finishOnDisable(m_slide);
        connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_at = value.toReal();
            update();
        });
        connect(this, &QAbstractButton::toggled, this, [this](bool on) { slide(m_slide, this, m_at, on ? 1 : 0, 150); });
    }

    void Toggle::settle(bool on) {
        const QSignalBlocker blocker(this);
        setChecked(on);
        m_slide.stop();
        m_at = on ? 1 : 0;
        update();
    }

    void Toggle::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(0.45);
        const QRectF track(3, 3, width() - 6, height() - 6);
        const QColor off = underMouse() ? mix(c.strokeStrong, c.faint, 0.35) : c.strokeStrong;
        p.setPen(Qt::NoPen);
        p.setBrush(mix(off, c.accent, m_at));
        p.drawRoundedRect(track, track.height() / 2, track.height() / 2);
        const qreal knob = track.height() - 6;
        const qreal x = track.left() + 3 + (track.width() - knob - 6) * m_at;
        p.setBrush(mix(c.dark ? c.text : QColor(Qt::white), c.onAccent, m_at));
        p.drawEllipse(QRectF(x, track.top() + 3, knob, knob));
        focusRing(p, this, rect(), height() / 2.0 - 1);
    }

    // ---- Segments ----

    Segments::Segments(const QList<Item> &items, const QString &name, bool glyphsOnly, QWidget *parent)
        : QWidget(parent), m_items(items), m_glyphsOnly(glyphsOnly) {
        setAccessibleName(name);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        finishOnDisable(m_slide);
        connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_at = value.toReal();
            update();
        });
        announce();
    }

    void Segments::announce() { setAccessibleDescription(m_items.value(m_current).text); }

    void Segments::setCurrent(int index) {
        if (index == m_current || index < 0 || index >= m_items.size()) return;
        m_previous = m_current;
        m_current = index;
        announce();
        slide(m_slide, this, 0, 1, 170);
        update();
    }

    qreal Segments::itemWidth(int index) const {
        if (m_glyphsOnly) return 38;
        return 12 + 17 + 7 + std::ceil(QFontMetricsF(Fenosa::font(13, QFont::DemiBold)).horizontalAdvance(m_items[index].text)) + 14;
    }

    QRectF Segments::itemRect(int index) const {
        qreal x = 3;
        for (int i = 0; i < index; ++i) x += itemWidth(i);
        return {x, 3, itemWidth(index), height() - 6.0};
    }

    QSize Segments::sizeHint() const {
        qreal w = 6;
        for (int i = 0; i < m_items.size(); ++i) w += itemWidth(i);
        return {qCeil(w), 38};
    }

    int Segments::itemAt(const QPointF &pos) const {
        for (int i = 0; i < m_items.size(); ++i)
            if (itemRect(i).contains(pos)) return i;
        return -1;
    }

    void Segments::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(c.stroke, 1));
        p.setBrush(c.dark ? c.side : mix(c.raised, c.stroke, 0.50));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
        const QRectF a = itemRect(m_previous);
        const QRectF b = itemRect(m_current);
        const QRectF at(a.x() + (b.x() - a.x()) * m_at, b.y(), a.width() + (b.width() - a.width()) * m_at, b.height());
        p.setPen(c.dark ? QPen(Qt::NoPen) : QPen(c.stroke, 1));
        p.setBrush(c.dark ? c.hover : c.surface);
        p.drawRoundedRect(at, 9, 9);
        for (int i = 0; i < m_items.size(); ++i) {
            const QRectF r = itemRect(i);
            const bool on = i == m_current;
            const QColor ink = on ? c.text : i == m_hover ? c.text : c.muted;
            const QRectF art = m_glyphsOnly ? QRectF(r.center().x() - 9, r.center().y() - 9, 18, 18) : QRectF(r.x() + 12, r.center().y() - 8.5, 17, 17);
            drawGlyph(p, m_items[i].glyph, art, on ? c.accentText : ink, 1.7);
            if (m_glyphsOnly) continue;
            p.setPen(ink);
            p.setFont(Fenosa::font(13, on ? QFont::DemiBold : QFont::Medium));
            p.drawText(QRectF(r.x() + 36, r.y(), r.width() - 40, r.height()), Qt::AlignVCenter | Qt::AlignLeft, m_items[i].text);
        }
        focusRing(p, this, rect(), 11);
    }

    void Segments::mousePressEvent(QMouseEvent *event) {
        const int index = itemAt(event->position());
        if (event->button() != Qt::LeftButton || index < 0 || index == m_current) return;
        emit picked(index);
    }

    void Segments::mouseMoveEvent(QMouseEvent *event) {
        const int index = itemAt(event->position());
        if (index == m_hover) return;
        m_hover = index;
        update();
    }

    void Segments::leaveEvent(QEvent *) {
        m_hover = -1;
        update();
    }

    void Segments::keyPressEvent(QKeyEvent *event) {
        const int step = event->key() == Qt::Key_Right || event->key() == Qt::Key_Down ? 1 : event->key() == Qt::Key_Left || event->key() == Qt::Key_Up ? -1 : 0;
        const int index = m_current + step;
        if (step == 0) return QWidget::keyPressEvent(event);
        if (index >= 0 && index < m_items.size()) emit picked(index);
    }

    bool Segments::event(QEvent *event) {
        if (event->type() == QEvent::ToolTip) {
            const auto *help = static_cast<QHelpEvent *>(event);
            const int index = itemAt(help->pos());
            if (index >= 0 && !m_items[index].tip.isEmpty()) QToolTip::showText(help->globalPos(), m_items[index].tip, this);
            else QToolTip::hideText();
            return true;
        }
        return QWidget::event(event);
    }

    // ---- ActionTile ----

    ActionTile::ActionTile(Glyph glyph, const QString &title, QWidget *parent)
        : QAbstractButton(parent), m_glyph(glyph), m_title(title), m_timer(new QTimer(this)) {
        prepare(this, title);
        setFixedSize(sizeHint());
        setToolTip(title);
        m_timer->setInterval(33);
        connect(Theme::instance(), &Theme::animationsChanged, this, &ActionTile::syncTimer);
        connect(m_timer, &QTimer::timeout, this, [this] {
            m_phase = std::fmod(m_phase + 0.014, 1.0);
            update(0, height() - 6, width(), 6);
        });
    }

    void ActionTile::setDetail(const QString &detail) {
        setAccessibleDescription(detail);
        setToolTip(accessibleName() + (detail.isEmpty() ? QString() : QStringLiteral("\n") + detail));
    }

    void ActionTile::setRunning(const QString &title, const QString &detail, int done, int total) {
        m_running = true;
        m_done = done;
        m_total = total;
        setAccessibleName(title);
        setDetail(detail);
        syncTimer();
        update();
    }

    void ActionTile::setIdle() {
        if (!m_running) return;
        m_running = false;
        setAccessibleName(m_title);
        syncTimer();
        update();
    }

    void ActionTile::syncTimer() {
        const bool turn = m_running && m_total == 0 && isVisible() && !window()->isMinimized() && animationsEnabled();
        if (turn && !m_timer->isActive()) m_timer->start();
        if (!turn) m_timer->stop();
    }

    void ActionTile::showEvent(QShowEvent *) { syncTimer(); }

    void ActionTile::hideEvent(QHideEvent *) { m_timer->stop(); }

    void ActionTile::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool hot = underMouse() && isEnabled();
        const QRectF body = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(hot ? c.strokeStrong : c.stroke, 1));
        p.setBrush(isDown() ? c.raised : hot ? mix(c.surface, c.raised, 0.6) : c.surface);
        p.drawRoundedRect(body, 11, 11);

        const QColor mark = m_running || hot ? c.accentText : isEnabled() ? c.muted : c.faint;
        const bool labelled = width() > 50 && (m_glyph == Glyph::Signal || m_glyph == Glyph::Gauge);
        const QRectF icon = labelled ? QRectF(10, body.center().y() - 10, 20, 20) : body.adjusted(8, 8, -8, -8);
        drawGlyph(p, m_running && isEnabled() ? Glyph::Close : m_glyph, icon, mark);
        if (labelled) {
            p.setFont(Fenosa::font(13, QFont::Medium));
            p.setPen(isEnabled() ? c.text : c.faint);
            p.drawText(body.adjusted(32, 0, -6, 0), Qt::AlignCenter, m_glyph == Glyph::Signal ? tr("Пинг") : tr("Скорость"));
        }
        if (m_running) {
            QPainterPath clip;
            clip.addRoundedRect(body, 11, 11);
            p.setClipPath(clip);
            const QRectF bar(0, height() - 4, width(), 3);
            p.fillRect(bar, c.raised);
            if (m_total > 0) {
                p.fillRect(QRectF(0, bar.y(), width() * std::clamp(double(m_done) / m_total, 0.02, 1.0), 3), c.accent);
            } else {
                const qreal span = width() * 0.28;
                const qreal at = animationsEnabled() ? m_phase * (width() + span) - span : width() * 0.36;
                p.fillRect(QRectF(at, bar.y(), span, 3), c.accent);
            }
            p.setClipping(false);
        }
        focusRing(p, this, rect(), 10);
    }

    // ---- PowerButton ----

    PowerButton::PowerButton(QWidget *parent) : QAbstractButton(parent), m_timer(new QTimer(this)) {
        finishOnDisable(m_light);
        connect(Theme::instance(), &Theme::animationsChanged, this, &PowerButton::syncTimer);
        prepare(this, tr("Подключиться"));
        setFixedSize(sizeHint());
        m_timer->setInterval(33);
        connect(m_timer, &QTimer::timeout, this, [this] {
            m_turn = std::fmod(m_turn + 7, 360.0);
            update();
        });
        connect(&m_light, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_lit = value.toReal();
            update();
        });
    }

    void PowerButton::setLook(Look look) {
        if (look == m_look) return;
        m_before = m_look;
        m_look = look;
        slide(m_light, this, 0, 1, 420);
        syncTimer();
        update();
    }

    void PowerButton::syncTimer() {
        const bool turn = m_look == Look::Busy && isVisible() && !window()->isMinimized() && animationsEnabled();
        if (turn && !m_timer->isActive()) m_timer->start();
        if (!turn) m_timer->stop();
    }

    void PowerButton::showEvent(QShowEvent *) { syncTimer(); }

    void PowerButton::hideEvent(QHideEvent *) { m_timer->stop(); }

    bool PowerButton::hitButton(const QPoint &pos) const {
        const QPointF d = QPointF(pos) - QRectF(rect()).center();
        return d.x() * d.x() + d.y() * d.y() <= width() * width() / 4.0;
    }

    void PowerButton::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF o = QRectF(rect()).center();
        const qreal size = width() / 160.0;
        const bool hot = underMouse() && isEnabled();
        const auto disc = [&](qreal r) { return QRectF(o.x() - r * size, o.y() - r * size, 2 * r * size, 2 * r * size); };

        const qreal press = isDown() ? 1.5 : 0;
        const QRectF face = disc(65 - press);
        const auto ink = [&](Look look) {
            if (look == Look::On) return c.dark ? QColor("#66caff") : QColor("#226bec");
            if (look == Look::Doubt) return c.fair;
            if (look == Look::Busy) return c.strokeStrong;
            return c.dark ? QColor("#ff626e") : QColor("#d83449");
        };
        const QColor edge = mix(ink(m_before), ink(m_look), m_lit);
        QRadialGradient halo(o, 79 * size);
        halo.setColorAt(0, c.surface);
        halo.setColorAt(0.65, mix(c.surface, edge, hot ? 0.18 : 0.08));
        halo.setColorAt(0.82, alpha(edge, hot ? 0.42 : 0.29));
        halo.setColorAt(1, alpha(edge, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(halo);
        p.drawEllipse(disc(79));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(edge, 4.5 * size));
        p.drawEllipse(face);
        if (m_look == Look::Busy) {
            p.setPen(QPen(c.strokeStrong, 3 * size, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(face);
            p.setPen(QPen(c.accent, 3 * size, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(face, qRound((90 - m_turn) * 16), -100 * 16);
        }
        drawGlyph(p, Glyph::Power, disc(23), alpha(mix(ink(m_before), ink(m_look), m_lit), isEnabled() ? 1 : 0.8), 4.2 * size);
        if (hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
            p.setPen(QPen(c.accent, 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(disc(77));
        }
    }

    // ---- Toast ----

    Toast::Toast(QWidget *parent) : QWidget(parent), m_timer(new QTimer(this)) {
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(tr("Сообщение"));
        m_timer->setSingleShot(true);
        connect(m_timer, &QTimer::timeout, this, &QWidget::hide);
        parent->installEventFilter(this);
        hide();
    }

    void Toast::say(const QString &text, Tone tone) {
        m_text = text.trimmed();
        m_tone = tone;
        if (m_text.isEmpty()) return hide();
        setAccessibleDescription(m_text);
        place();
        show();
        raise();
        update();
        // Long enough to read; a click closes it earlier.
        m_timer->start(static_cast<int>(std::clamp<qsizetype>(2600 + m_text.size() * 45, 3200, 12000)));
    }

    void Toast::place() {
        const QFontMetricsF fm(Fenosa::font(14, QFont::Medium));
        const qreal room = std::min(560.0, parentWidget()->width() - 48.0) - 62;
        const QRectF text = fm.boundingRect(QRectF(0, 0, room, 400), Qt::TextWordWrap | Qt::AlignLeft, m_text);
        const QSize size(qCeil(text.width()) + 64, std::max(44, qCeil(text.height()) + 24));
        setGeometry(QRect(QPoint((parentWidget()->width() - size.width()) / 2, parentWidget()->height() - size.height() - 22), size));
    }

    void Toast::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(m_tone == Tone::Bad ? alpha(c.bad, 0.55) : c.strokeStrong, 1));
        p.setBrush(c.dark ? c.hover : c.surface);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 14, 14);
        drawGlyph(p, m_tone == Tone::Good ? Glyph::Check : m_tone == Tone::Bad ? Glyph::Warning : Glyph::Info, QRectF(15, height() / 2.0 - 10, 20, 20), toneColor(m_tone), 1.9);
        p.setPen(c.text);
        p.setFont(Fenosa::font(14, QFont::Medium));
        p.drawText(QRectF(46, 0, width() - 60, height()), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, m_text);
    }

    void Toast::mousePressEvent(QMouseEvent *) { hide(); }

    bool Toast::eventFilter(QObject *watched, QEvent *event) {
        if (event->type() == QEvent::Resize && isVisible()) place();
        return QWidget::eventFilter(watched, event);
    }
} // namespace Fenosa
