// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Home.h"
#include "include/ui/fenosa/ServerList.h"

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QIntValidator>
#include <QPushButton>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedLayout>
#include <QTextEdit>
#include <QToolTip>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Fenosa {
    namespace {
        constexpr int samples = 60;

        class ModeLabel final : public QLabel {
        public:
            ModeLabel(const QString &name, Toggle *toggle, QWidget *parent) : QLabel(name, parent), m_toggle(toggle) {
                setObjectName("strong");
                setCursor(Qt::PointingHandCursor);
                setBuddy(toggle);
            }

        protected:
            void mouseReleaseEvent(QMouseEvent *event) override {
                if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) m_toggle->click();
            }

        private:
            Toggle *m_toggle;
        };

        QString duration(qint64 since) {
            const qint64 seconds = std::max<qint64>(0, QDateTime::currentSecsSinceEpoch() - since);
            const auto two = [](qint64 n) { return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')); };
            const qint64 hours = seconds / 3600;
            return hours > 0 ? QStringLiteral("%1:%2:%3").arg(hours).arg(two(seconds / 60 % 60), two(seconds % 60))
                             : QStringLiteral("%1:%2").arg(two(seconds / 60), two(seconds % 60));
        }
    } // namespace

    // ---- Hero ----

    Hero::Hero(Backend *backend, QWidget *parent)
        : QWidget(parent), m_backend(backend), m_power(new PowerButton(this)),
          m_modes(new QWidget(this)),
          m_fix(new PillButton(Glyph::Refresh, tr("Применить"), false, this)),
          m_fastest(new PillButton(Glyph::Bolt, tr("Самый быстрый"), true, this)) {
        m_fastest->setToolTip(tr("Проверить все серверы подписки и подключиться к серверу с минимальным пингом"));
        m_fastest->setAccessibleDescription(m_fastest->toolTip());
        connect(m_fastest, &QAbstractButton::clicked, this, [this] {
            QList<int> ids;
            for (const auto &server : m_backend->servers()) ids.append(server.id);
            m_backend->testLatency(ids, true);
        });
        connect(m_backend, &Backend::testChanged, this, &Hero::sync);
        connect(m_backend, &Backend::serversReset, this, &Hero::sync);
        auto *modes = new QVBoxLayout(m_modes);
        modes->setContentsMargins(0, 0, 0, 0);
        modes->setSpacing(6);
        const auto addMode = [&](const QString &name, const QString &tip) {
            auto *toggle = new Toggle(name, m_modes);
            toggle->setToolTip(tip);
            toggle->setAccessibleDescription(tip);
            auto *label = new ModeLabel(name, toggle, m_modes);
            label->setToolTip(tip);
            auto *row = new QHBoxLayout;
            row->setSpacing(10);
            row->addWidget(toggle);
            row->addWidget(label, 1);
            modes->addLayout(row);
            connect(toggle, &QAbstractButton::clicked, this, [this] {
                m_backend->setMode(connectionMode(m_tun->isChecked(), m_proxy->isChecked()));
            });
            return toggle;
        };
        m_tun = addMode(tr("Все приложения"), tr("VPN через TUN с учётом правил маршрутизации. Могут потребоваться права администратора."));
        m_proxy = addMode(tr("Системный прокси"), tr("Для программ, которые используют системные настройки прокси."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumSize(250, 410);
        connect(m_power, &QAbstractButton::clicked, this, &Hero::press);
        connect(m_fix, &QAbstractButton::clicked, this, [this] { m_backend->applyRestart(); });
        connect(m_backend, &Backend::statusChanged, this, &Hero::sync);
        connect(m_backend, &Backend::traffic, this, &Hero::addTraffic);
        m_fix->hide();
        sync();
    }

    void Hero::press() {
        if (m_status.link == Link::Off) {
            const int id = m_backend->chosen();
            if (id < 0) return emit m_backend->notice(tr("Сначала выберите сервер в списке."), Tone::Neutral);
            m_backend->connectTo(id);
        } else {
            m_backend->disconnectNow();
        }
    }

    void Hero::sync() {
        const Status before = m_status;
        m_status = m_backend->status();
        const bool on = m_status.link == Link::On;
        if (!on || before.serverId != m_status.serverId || before.since != m_status.since) {
            m_down.clear();
            m_up.clear();
        }
        using Look = PowerButton::Look;
        const bool busy = m_status.link == Link::Connecting || m_status.link == Link::Stopping || (on && m_status.proof == Proof::Checking);
        m_fastest->setEnabled(!busy && m_backend->test().kind == Test::Kind::None && m_status.serverId >= 0);
        m_power->setLook(busy ? Look::Busy : on ? (m_status.proof == Proof::Silent ? Look::Doubt : Look::On) : Look::Off);
        const QString action = m_status.link == Link::Off ? tr("Подключиться") : m_status.link == Link::Connecting ? tr("Отменить подключение") : tr("Отключиться");
        m_power->setAccessibleName(action);
        m_power->setToolTip(action);
        m_power->setEnabled(m_status.link != Link::Stopping && (m_status.link != Link::Off || m_status.serverId >= 0));
        if (m_proxy->isChecked() != usesProxy(m_status.mode)) m_proxy->settle(usesProxy(m_status.mode));
        if (m_tun->isChecked() != usesTun(m_status.mode)) m_tun->settle(usesTun(m_status.mode));
        m_fix->setVisible(m_status.restartNeeded && on);
        const Words w = words();
        m_showDetails = !w.meta.isEmpty();
        if (m_status.restartNeeded != before.restartNeeded || m_status.link != before.link ||
            m_status.proof != before.proof || m_status.mode != before.mode) layoutControls();
        setAccessibleName(QStringLiteral("%1. %2. %3").arg(w.state, w.title, w.meta));
        update();
    }

    void Hero::addTraffic(double down, double up) {
        if (m_status.link != Link::On) return;
        m_down.append(down);
        m_up.append(up);
        if (m_down.size() > samples) {
            m_down.removeFirst();
            m_up.removeFirst();
        }
        if (isVisible()) update();
    }

    Hero::Words Hero::words() const {
        const auto &c = colors();
        const auto &s = m_status;
        Words w;
        w.title = s.server.isEmpty() ? tr("Нет доступных серверов") : s.server;
        if (s.blocked) {
            w = {Glyph::Lock, c.bad, tr("Доступ к сети заблокирован"), w.title, tr("Соединение оборвалось. Трафик не выпускается в обход Feno.")};
        } else if (s.link == Link::Connecting) {
            w = {Glyph::Bolt, c.accentText, tr("Подключаемся"), w.title, tr("Запускаем соединение…")};
        } else if (s.link == Link::Stopping) {
            w = {Glyph::Bolt, c.muted, tr("Отключаемся"), w.title, tr("Возвращаем настройки сети…")};
        } else if (s.link == Link::On && s.proof == Proof::Checking) {
            w = {Glyph::Bolt, c.accentText, tr("Проверяем ответ"), w.title, tr("Соединение запущено, ждём ответа через сервер…")};
        } else if (s.link == Link::On && s.proof == Proof::Silent) {
            if (s.mode == Mode::SystemProxy) {
                w = {Glyph::Warning, c.fair, tr("Прокси не прошёл проверку"), w.title, tr("Включите «Все приложения» ниже.")};
            } else if (s.mode == Mode::Combined) {
                w = {Glyph::Warning, c.fair, tr("Проверка не прошла"), w.title, tr("Отключите системный прокси или выберите другой сервер.")};
            } else {
                w = {Glyph::Warning, c.fair, tr("Сервер не отвечает"), w.title, tr("Соединение запущено, но ответа через него нет. Попробуйте другой сервер.")};
            }
        } else if (s.link == Link::On) {
            QStringList meta;
            if (s.latency > 0) meta << latencyText(s.latency);
            if (s.since > 0) meta << duration(s.since);
            w = {Glyph::Check, c.linked, s.selectedOnly ? tr("Подключено · только выбранное") : tr("Подключено"), w.title, meta.join(QStringLiteral("  ·  "))};
            if (s.mode == Mode::SystemProxy) {
                if (!w.meta.isEmpty()) w.meta += QLatin1Char('\n');
                w.meta += tr("Некоторые приложения игнорируют прокси.");
            }
        } else if (!s.error.isEmpty()) {
            w = {Glyph::Warning, c.bad, tr("Ошибка подключения"), w.title, s.error};
        } else {
            w = {Glyph::Power, c.muted, tr("Отключено"), w.title, s.server.isEmpty() ? tr("Обновите подписку, чтобы получить список серверов.") : QString()};
        }
        if (s.mode == Mode::Combined) {
            if (s.link == Link::On && s.proof == Proof::Answered && s.selectedOnly) {
                w.state = tr("Подключено · TUN + прокси");
                w.meta.prepend(tr("Только выбранное · "));
            } else {
                w.state += tr(" · TUN + прокси");
            }
        } else if (s.mode == Mode::PortOnly) {
            w.state += tr(" · Только порт");
        }
        return w;
    }

    QRectF Hero::trafficRect() const {
        const qreal top = m_fastest->geometry().bottom() + 114;
        return {20, top, width() - 40.0, std::min(80.0, m_modes->y() - top - 12)};
    }

    void Hero::resizeEvent(QResizeEvent *) { layoutControls(); }

    void Hero::layoutControls() {
        const int center = width() / 2;
        m_fix->adjustSize();
        const int bottom = height() - 16 - (m_fix->isHidden() ? 0 : m_fix->height() + 8);
        if (!m_fix->isHidden()) m_fix->move(center - m_fix->width() / 2, bottom + 8);
        const int modeHeight = m_modes->sizeHint().height();
        m_modes->setGeometry(18, bottom - modeHeight, width() - 36, modeHeight);
        m_fastest->adjustSize();
        const int powerSize = std::clamp(std::min(width() / 2, bottom - modeHeight - 230), 86, 220);
        const int margin = std::max(4, (bottom - modeHeight - powerSize - 240) / 2);
        m_power->setFixedSize(powerSize, powerSize);
        m_power->move(center - powerSize / 2, margin);
        m_fastest->move(center - m_fastest->width() / 2, margin + powerSize + 4);
    }

    void Hero::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF body = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath card;
        card.addRoundedRect(body, 14, 14);
        p.fillPath(card, c.surface);
        p.setPen(QPen(c.stroke, 1));
        p.drawPath(card);

        // A family of contour lines fades before the status label.
        p.save();
        p.setClipPath(card);
        const qreal horizon = m_fastest->y() + 20;
        QLinearGradient ink(0, 0, 0, horizon);
        ink.setColorAt(0, alpha(c.accentText, c.dark ? 0.32 : 0.25));
        ink.setColorAt(1, alpha(c.accentText, 0));
        p.setPen(QPen(ink, 0.9));
        for (int y = -40; y < horizon + 40; y += 10) {
            QPainterPath contour;
            for (int x = 0; x <= width() + 4; x += 4) {
                const double wave = 22 * std::sin(x * 0.025 + y * 0.012) + 10 * std::cos(x * 0.048 - y * 0.018)
                                    + 4 * std::sin(x * 0.092 + y * 0.025);
                if (x == 0) contour.moveTo(x, y + wave);
                else contour.lineTo(x, y + wave);
            }
            p.drawPath(contour);
        }
        p.restore();
        p.drawLine(18, m_modes->y() - 6, width() - 18, m_modes->y() - 6);
        const Words w = words();
        const bool traffic = m_status.link == Link::On && !m_down.isEmpty() && trafficRect().height() >= 18;
        const qreal x = 14;
        const qreal room = width() - 2 * x;
        const qreal y = m_fastest->geometry().bottom() + 10;

        // State.
        const QFont state = Fenosa::font(12, QFont::DemiBold);
        const QFontMetricsF stateMetrics(state);
        const qreal stateWidth = std::min(room, stateMetrics.horizontalAdvance(w.state) + 36);
        const QRectF pill((width() - stateWidth) / 2, y, stateWidth, 22);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(w.ink, c.dark ? 0.13 : 0.12));
        p.drawRoundedRect(pill, 11, 11);
        drawGlyph(p, w.glyph, QRectF(pill.x() + 7, pill.y() + 4, 14, 14), w.ink, 2);
        p.setPen(w.ink);
        p.setFont(state);
        p.drawText(pill.adjusted(25, 0, -7, 0), Qt::AlignVCenter | Qt::AlignLeft, stateMetrics.elidedText(w.state, Qt::ElideRight, stateWidth - 32));

        // Server.
        const int flagWidth = m_status.server.isEmpty() ? 0 : 39;
        QFont title = Fenosa::font(22, QFont::DemiBold);
        if (QFontMetricsF(title).horizontalAdvance(w.title) > room - flagWidth) title = Fenosa::font(18, QFont::DemiBold);
        const QFontMetricsF titleMetrics(title);
        const QString name = titleMetrics.elidedText(w.title, Qt::ElideRight, room - flagWidth);
        const qreal start = (width() - titleMetrics.horizontalAdvance(name) - flagWidth) / 2;
        if (flagWidth) drawFlag(p, m_status.flag, QRectF(start, y + 34, 30, 20));
        p.setFont(title);
        p.setPen(c.text);
        p.drawText(QRectF(start + flagWidth, y + 29, room - flagWidth, 30), Qt::AlignVCenter | Qt::AlignLeft, name);

        // With no traffic graph, use the spare height for connection errors.
        const QFont meta = Fenosa::font(13, QFont::Normal, true);
        p.setFont(meta);
        p.setPen(c.muted);
        const qreal detailHeight = traffic ? 36 : std::max(36.0, m_modes->y() - y - 78);
        m_metaRect = m_showDetails ? QRectF(x, y + 62, room, detailHeight) : QRectF();
        m_metaFull = w.meta;
        const QFontMetricsF metaMetrics(meta);
        QString shown = w.meta.trimmed();
        const auto fits = [&](const QString &text) { return metaMetrics.boundingRect(QRectF(0, 0, room, 1000), Qt::TextWordWrap, text).height() <= m_metaRect.height(); };
        if (!fits(shown)) {
            while (shown.size() > 8 && !fits(shown + QStringLiteral("…"))) shown.chop(4);
            shown = shown.trimmed() + QStringLiteral("…");
        }
        p.drawText(m_metaRect, Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, shown);

        if (!traffic) return;

        // Traffic: the last minute, download as the filled line.
        const QRectF t = trafficRect();
        const QFont number = Fenosa::font(14, QFont::DemiBold, true);
        const auto rate = [&](qreal at, Glyph glyph, double value, const QColor &ink) {
            drawGlyph(p, glyph, QRectF(at, t.y() + 2, 14, 14), ink, 2);
            p.setFont(number);
            p.setPen(c.text);
            p.drawText(QRectF(at + 19, t.y(), t.width() / 2 - 19, 18), Qt::AlignVCenter | Qt::AlignLeft, speedText(value));
        };
        rate(t.x(), Glyph::ArrowDown, m_down.last(), c.accentText);
        rate(t.x() + t.width() / 2 + 4, Glyph::ArrowUp, m_up.last(), c.muted);
        if (t.height() < 40) return;
        const QRectF plot = t.adjusted(0, 30, 0, 0);
        const double top = std::max({1024.0 * 64, *std::ranges::max_element(m_down), *std::ranges::max_element(m_up)});
        const auto line = [&](const QList<double> &values) {
            QPainterPath path;
            const qreal step = plot.width() / (samples - 1);
            for (int i = 0; i < values.size(); ++i) {
                const QPointF at(plot.right() - (values.size() - 1 - i) * step, plot.bottom() - 2 - (plot.height() - 4) * std::sqrt(values[i] / top));
                if (i == 0) path.moveTo(at);
                else path.lineTo(at);
            }
            return path;
        };
        p.setPen(QPen(c.stroke, 1));
        p.drawLine(plot.bottomLeft(), plot.bottomRight());
        const QPainterPath down = line(m_down);
        if (m_down.size() > 1) {
            QPainterPath area = down;
            area.lineTo(plot.bottomRight());
            area.lineTo(plot.right() - (m_down.size() - 1) * plot.width() / (samples - 1), plot.bottom());
            area.closeSubpath();
            QLinearGradient fill(plot.topLeft(), plot.bottomLeft());
            fill.setColorAt(0, alpha(c.accent, 0.28));
            fill.setColorAt(1, alpha(c.accent, 0.02));
            p.fillPath(area, fill);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.faint, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line(m_up));
        p.setPen(QPen(c.accent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(down);
    }

    bool Hero::event(QEvent *event) {
        if (event->type() == QEvent::ToolTip) {
            const auto *help = static_cast<QHelpEvent *>(event);
            if (m_metaRect.contains(help->pos()) && !m_metaFull.isEmpty()) QToolTip::showText(help->globalPos(), m_metaFull, this);
            else QToolTip::hideText();
            return true;
        }
        return QWidget::event(event);
    }

    // ---- SubscriptionButton ----

    SubscriptionButton::SubscriptionButton(QWidget *parent) : QAbstractButton(parent) {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_Hover);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    }

    void SubscriptionButton::show(const Subscription &subscription) {
        m_subscription = subscription;
        setAccessibleName(tr("Подписка: %1. Открыть список подписок").arg(subscription.name));
        setAccessibleDescription(details());
        setToolTip(QStringLiteral("<b>%1</b><br>%2").arg(subscription.name.toHtmlEscaped(), details().toHtmlEscaped()));
        updateGeometry();
        update();
    }

    QString SubscriptionButton::details() const {
        const auto &s = m_subscription;
        QStringList parts;
        if (!s.remote) parts << tr("Добавлены вручную");
        if (s.total > 0) parts << tr("%1 из %2").arg(dataSize(s.used), dataSize(s.total));
        else if (s.used > 0) parts << dataSize(s.used);
        if (s.expires > 0) {
            const auto date = QDateTime::fromSecsSinceEpoch(s.expires);
            parts << (date < QDateTime::currentDateTime() ? tr("срок истёк") : tr("до %1").arg(QLocale(QLocale::Russian).toString(date.date(), "d MMMM yyyy")));
        }
        if (parts.isEmpty()) parts << (s.updating ? tr("Обновление…") : plural(s.servers, tr("сервер"), tr("сервера"), tr("серверов")));
        return parts.join(QStringLiteral("  ·  "));
    }

    QSize SubscriptionButton::sizeHint() const {
        const qreal name = QFontMetricsF(Fenosa::font(17, QFont::DemiBold)).horizontalAdvance(m_subscription.name) + 26;
        const qreal line = QFontMetricsF(Fenosa::font(12.5, QFont::Normal, true)).horizontalAdvance(details());
        return {static_cast<int>(std::ceil(std::max(name, line))) + 60, 42};
    }

    void SubscriptionButton::paintEvent(QPaintEvent *) {
        const auto &c = colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (underMouse() || isDown()) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.raised);
            p.drawRoundedRect(rect(), 12, 12);
        }
        const QFont name = Fenosa::font(17, QFont::DemiBold);
        const QFontMetricsF nameMetrics(name);
        const QRectF badge(5, 5, 32, 32);
        p.setPen(Qt::NoPen);
        p.setBrush(c.accentSoft);
        p.drawRoundedRect(badge, 11, 11);
        drawGlyph(p, !m_subscription.remote ? Glyph::Folder : Glyph::Link, badge.adjusted(7, 7, -7, -7), c.accentText);
        const qreal room = width() - 58;
        const QString shown = nameMetrics.elidedText(m_subscription.name, Qt::ElideRight, room - 26);
        p.setFont(name);
        p.setPen(c.text);
        p.drawText(QRectF(46, 1, room, 22), Qt::AlignVCenter | Qt::AlignLeft, shown);
        drawGlyph(p, Glyph::Down, QRectF(46 + nameMetrics.horizontalAdvance(shown) + 5, 4, 16, 16), c.muted, 2);
        const QFont line = Fenosa::font(12.5, QFont::Normal, true);
        p.setFont(line);
        const bool expired = m_subscription.expires > 0 && m_subscription.expires < QDateTime::currentSecsSinceEpoch();
        p.setPen(expired ? c.bad : c.muted);
        p.drawText(QRectF(46, 22, room, 18), Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(line).elidedText(details(), Qt::ElideRight, room));
        focusRing(p, this, rect(), 11);
    }

    // ---- Welcome ----

    namespace {
        bool isSubscriptionUrl(const QString &text) {
            const QUrl url(text, QUrl::StrictMode);
            return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty()
                   && !url.authority().contains(QLatin1Char('@'));
        }

        // Only an explicit paste may start a download. Editing a URL one character
        // at a time must never submit a partially typed address.
        class SubscriptionInput final : public QLineEdit {
        public:
            SubscriptionInput(Backend *backend, QWidget *parent) : QLineEdit(parent), m_backend(backend) {
                setPlaceholderText(tr("Вставьте ссылку на подписку"));
                setAccessibleName(placeholderText());
                setClearButtonEnabled(true);
                setMinimumHeight(40);
                connect(this, &QLineEdit::returnPressed, this, [this] {
                    if (!submit()) m_backend->addSubscription(text().trimmed());
                });
            }

        protected:
            void keyPressEvent(QKeyEvent *event) override {
                if (event->matches(QKeySequence::Paste)) {
                    if (!event->isAutoRepeat()) pasteLink();
                    event->accept();
                    return;
                }
                QLineEdit::keyPressEvent(event);
            }

            void contextMenuEvent(QContextMenuEvent *event) override {
                auto *menu = makeMenu(this);
                menu->addAction(tr("Отменить"), this, &QLineEdit::undo)->setEnabled(isUndoAvailable());
                menu->addAction(tr("Вернуть"), this, &QLineEdit::redo)->setEnabled(isRedoAvailable());
                menu->addSeparator();
                menu->addAction(tr("Вырезать"), this, &QLineEdit::cut)->setEnabled(hasSelectedText());
                menu->addAction(tr("Копировать"), this, &QLineEdit::copy)->setEnabled(hasSelectedText());
                menu->addAction(tr("Вставить"), this, [this] { pasteLink(); });
                menu->addAction(tr("Выделить всё"), this, &QLineEdit::selectAll)->setEnabled(!text().isEmpty());
                menu->popup(event->globalPos());
            }

        private:
            void pasteLink() {
                const auto pasted = QApplication::clipboard()->text().trimmed();
                if (isSubscriptionUrl(pasted)) {
                    setText(pasted);
                    submit();
                } else if (!pasted.isEmpty()) {
                    insert(pasted);
                }
            }

            bool submit() {
                const auto link = text().trimmed();
                if (!isSubscriptionUrl(link)) return false;
                setText({});
                m_backend->pasteSubscription(link);
                return true;
            }

            Backend *m_backend;
        };
    } // namespace

    Welcome::Welcome(Backend *backend, QWidget *parent) : QWidget(parent) {
        auto *box = new QVBoxLayout(this);
        box->setContentsMargins(24, 24, 24, 40);
        box->setSpacing(10);
        box->addStretch(1);
        box->addSpacing(132);
        auto *title = makeLabel(tr("Добавьте подписку"), "title", this);
        title->setAlignment(Qt::AlignCenter);
        title->setWordWrap(true);
        box->addWidget(title);
        auto *text = makeLabel(tr("Вставьте ссылку для загрузки серверов."), "muted", this);
        text->setAlignment(Qt::AlignCenter);
        text->setWordWrap(true);
        text->setMinimumWidth(310);
        text->setMinimumHeight(44);
        box->addWidget(text, 0, Qt::AlignHCenter);
        box->addSpacing(8);
        auto *form = new QWidget(this);
        form->setMaximumWidth(470);
        auto *row = new QHBoxLayout(form);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        auto *input = new SubscriptionInput(backend, form);
        row->addWidget(input, 1);
        auto *add = new PillButton(Glyph::Plus, tr("Вручную"), true, form);
        add->setToolTip(tr("Открыть настройки подписки или добавить ключ сервера"));
        connect(add, &QAbstractButton::clicked, this, [backend, input] { backend->addSubscription(input->text().trimmed()); });
        row->addWidget(add);
        auto *center = new QHBoxLayout;
        center->addStretch();
        center->addWidget(form, 100);
        center->addStretch();
        box->addLayout(center);
        auto *hint = makeLabel(tr("При вставке провайдеру передаётся ID устройства."), "muted", this);
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        hint->setMinimumHeight(36);
        box->addWidget(hint, 0, Qt::AlignHCenter);
        box->addStretch(2);
    }

    void Welcome::paintEvent(QPaintEvent *) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto *title = findChild<QLabel *>("title");
        const qreal size = 88;
        const QRectF mark(width() / 2.0 - size / 2, title->y() - size - 34, size, size);
        const auto &c = colors();
        QRadialGradient wash(mark.center(), 190);
        wash.setColorAt(0, alpha(c.accent, 0.16));
        wash.setColorAt(1, alpha(c.accent, 0));
        p.fillRect(rect(), wash);
        p.fillPath(wingMark(mark), wingBrush(mark));
    }

    // ---- Home ----

    Home::Home(Backend *backend, QWidget *parent) : QWidget(parent), m_backend(backend) {
        m_stack = new QStackedLayout(this);
        m_stack->addWidget(new Welcome(backend, this));
        auto *paste = new QShortcut(QKeySequence::Paste, this);
        paste->setAutoRepeat(false);
        connect(paste, &QShortcut::activated, this, [this] {
            if (!isVisible() || !window()->isActiveWindow() || QApplication::activeModalWidget() || QApplication::activePopupWidget()) return;
            const auto *focus = QApplication::focusWidget();
            if (focus && (focus->window() != window() || qobject_cast<const QLineEdit *>(focus) ||
                          qobject_cast<const QTextEdit *>(focus) || qobject_cast<const QPlainTextEdit *>(focus))) return;
            const QString text = QApplication::clipboard()->text().trimmed();
            if (isSubscriptionUrl(text)) m_backend->pasteSubscription(text);
            else emit m_backend->notice(tr("Вставьте HTTPS-ссылку на подписку."), Tone::Neutral);
        });
        auto *page = new QWidget(this);
        m_stack->addWidget(page);

        auto *columns = new QHBoxLayout(page);
        columns->setSpacing(16);
        auto *box = new QVBoxLayout;
        box->setSpacing(8);
        columns->addLayout(box, 3);

        m_controls = new QWidget(this);
        auto *top = new QHBoxLayout(m_controls);
        top->setSpacing(4);
        top->setContentsMargins(0, 0, 0, 0);
        m_subscription = new SubscriptionButton(m_controls);
        m_subscription->setMaximumWidth(260);
        m_more = new GlyphButton(Glyph::Dots, tr("Действия с подпиской"), m_controls);
        top->addWidget(m_subscription);
        top->addWidget(m_more);

        m_hero = new Hero(backend, page);
        columns->addWidget(m_hero, 2);

        m_refresh = new ActionTile(Glyph::Refresh, tr("Обновить подписку"), page);
        m_latency = new ActionTile(Glyph::Signal, tr("Проверить задержку"), page);
        m_speed = new ActionTile(Glyph::Gauge, tr("Проверить скорость"), page);
        auto *tools = new QHBoxLayout;
        tools->setSpacing(5);
        tools->setContentsMargins(4, 0, 0, 0);
        m_count = makeLabel({}, "strong", page);
        m_search = new QLineEdit(page);
        m_search->setPlaceholderText(tr("Найти сервер"));
        m_search->setAccessibleName(tr("Найти сервер"));
        m_search->setClearButtonEnabled(true);
        m_search->setMaximumWidth(260);
        m_search->setMinimumWidth(130);
        m_sort = new GlyphButton(Glyph::Sort, tr("Сортировка серверов"), page);
        m_sort->setToolTip(tr("Сортировка по пингу ↑"));
        tools->addWidget(m_count);
        tools->addSpacing(6);
        for (auto *tile : {m_refresh, m_latency, m_speed}) tools->addWidget(tile);
        tools->addStretch(1);
        tools->addWidget(m_sort);
        box->addLayout(tools);
        box->addWidget(m_search);
        m_search->hide();
        auto *dismiss = new QShortcut(QKeySequence(Qt::Key_Escape), m_search);
        dismiss->setContext(Qt::WidgetShortcut);
        connect(dismiss, &QShortcut::activated, this, [this] {
            m_search->clear();
            m_search->hide();
            m_list->setFocus();
        });

        auto *servers = new QFrame(page);
        servers->setObjectName("card");
        auto *rows = new QVBoxLayout(servers);
        rows->setContentsMargins(5, 5, 5, 5);
        m_list = new ServerList(servers);
        m_list->servers()->setTagSource([backend](int id) { return backend->serverTags(id); });
        rows->addWidget(m_list);
        box->addWidget(servers, 1);

        connect(m_subscription, &QAbstractButton::clicked, this, &Home::openSwitcher);
        connect(m_more, &QAbstractButton::clicked, this, &Home::openSubscriptionMenu);
        connect(m_refresh, &QAbstractButton::clicked, this, [this] { m_backend->refreshSubscription(m_backend->subscription()); });
        connect(m_latency, &QAbstractButton::clicked, this, [this] {
            if (m_latency->running()) m_backend->stopTest();
            else m_backend->testLatency(m_list->servers()->shownIds());
        });
        connect(m_speed, &QAbstractButton::clicked, this, [this] {
            if (m_speed->running()) m_backend->stopTest();
            else m_backend->testSpeed(m_backend->chosen());
        });
        connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
            m_list->servers()->setQuery(text.trimmed());
            syncListTools();
            syncTest();
        });
        connect(m_search, &QLineEdit::returnPressed, this, [this] {
            if (m_list->servers()->rowCount() == 0) return;
            m_list->setFocus(Qt::TabFocusReason);
            m_list->setCurrentIndex(m_list->servers()->index(0));
        });
        connect(m_sort, &QAbstractButton::clicked, this, &Home::openSortMenu);
        connect(m_list, &ServerList::picked, this, [this](int id) { m_backend->choose(id); });
        connect(m_list, &ServerList::favoriteToggled, this, [this](int id, bool on) { m_backend->setFavorite(id, on); });
        connect(m_list, &ServerList::latencyWanted, this, [this](int id) { m_backend->testLatency({id}); });
        connect(m_list, &ServerList::speedWanted, m_backend, &Backend::testSpeed);
        connect(m_list, &ServerList::configWanted, m_backend, &Backend::showServerConfig);

        connect(m_backend, &Backend::subscriptionsChanged, this, &Home::syncSubscriptions);
        connect(m_backend, &Backend::serversReset, this, &Home::syncServers);
        connect(m_backend, &Backend::serversChanged, this, [this](const QList<int> &ids) {
            m_list->servers()->update(m_backend->serversById(ids));
            syncListTools();
        });
        connect(m_backend, &Backend::statusChanged, this, &Home::syncStatus);
        connect(m_backend, &Backend::latencyPending, m_list->servers(), &ServerModel::setPending);
        connect(m_backend, &Backend::latencySettled, m_list->servers(), &ServerModel::settle);
        connect(m_backend, &Backend::testChanged, this, &Home::syncTest);

        const auto dress = [this] {
            const auto &c = colors();
            for (auto *action : m_search->actions())
                if (action->objectName() == "glass") delete action;
            auto *glass = m_search->addAction(QIcon(glyphPixmap(Glyph::Search, 18, c.faint, devicePixelRatioF())), QLineEdit::LeadingPosition);
            glass->setObjectName("glass");
        };
        dress();
        connect(Theme::instance(), &Theme::changed, this, dress);

        syncSubscriptions();
        syncServers();
        syncStatus();
        syncTest();
    }

    void Home::resizeEvent(QResizeEvent *event) {
        QWidget::resizeEvent(event);
        // Rows wider than this make the eye travel from the name to the latency.
        const bool wide = width() >= 810;
        m_latency->setFixedWidth(wide ? 88 : 36);
        m_speed->setFixedWidth(wide ? 114 : 36);
        const int side = std::max(12, (width() - 1480) / 2);
        m_stack->widget(1)->layout()->setContentsMargins(side, 8, side, 10);
    }

    void Home::focusSearch() {
        m_search->show();
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    }

    void Home::syncSubscriptions() {
        const auto list = m_backend->subscriptions();
        const bool empty = list.isEmpty() || (list.size() == 1 && list.first().servers == 0 && !list.first().remote);
        m_stack->setCurrentIndex(empty ? 0 : 1);
        m_controls->setVisible(!empty);
        const int current = m_backend->subscription();
        if (current != m_shownSubscription) {
            m_shownSubscription = current;
            m_lastLatency.clear();
            m_search->clear();
            m_list->scrollToTop();
        }
        m_updating = false;
        for (const auto &subscription : list) {
            if (subscription.id != current) continue;
            m_updating = subscription.updating;
            m_subscription->show(subscription);
            const bool remote = subscription.remote;
            m_refresh->setEnabled(remote && !subscription.updating);
            if (subscription.updating) {
                m_refresh->setRunning(tr("Обновляем подписку"), tr("Загрузка серверов…"), 0, 0);
            } else {
                m_refresh->setIdle();
                m_refresh->setDetail(remote ? agoText(subscription.updated) : tr("Ручной список"));
            }
        }
        syncListTools();
    }

    void Home::syncServers() {
        const int at = m_list->verticalScrollBar()->value();
        m_list->servers()->reset(m_backend->servers());
        m_list->verticalScrollBar()->setValue(at);
        syncStatus();
        syncListTools();
    }

    void Home::syncListTools() {
        const auto *model = m_list->servers();
        const int shown = model->rowCount();
        m_count->setText(shown == model->total() ? plural(shown, tr("сервер"), tr("сервера"), tr("серверов"))
                                                 : tr("%1 из %2").arg(shown).arg(model->total()));
        if (model->total() > 0) m_list->setEmptyText(tr("Серверы не найдены"), tr("Введите название страны или её код, например DE."));
        else if (m_updating) m_list->setEmptyText(tr("Загружаем серверы…"), {});
        else m_list->setEmptyText(tr("Список пуст"), tr("Обновите подписку или добавьте другую."));
        m_sort->setEnabled(model->total() > 1);
    }

    void Home::syncStatus() {
        m_list->servers()->setStatus(m_backend->status(), m_backend->chosen());
        syncTest();
    }

    void Home::syncTest() {
        const Test test = m_backend->test();
        const bool latency = test.kind == Test::Kind::Latency;
        const bool speed = test.kind == Test::Kind::Speed;
        const QList<Server> chosen = m_backend->chosen() < 0 ? QList<Server>{} : m_backend->serversById({m_backend->chosen()});
        const QString name = chosen.isEmpty() ? QString() : chosen.first().name;

        const auto previous = std::exchange(m_lastTest, test.kind);
        if (previous == Test::Kind::Latency && !latency) {
            int answered = 0;
            int asked = 0;
            // Use the final snapshot even when testChanged precedes the last row signal.
            m_list->servers()->reset(m_backend->servers());
            applySort(false);
            for (int row = 0; row < m_list->servers()->rowCount(); ++row) {
                const auto &server = m_list->servers()->at(row);
                if (server.latency == 0) continue;
                ++asked;
                if (server.latency > 0 || server.latency == -2) ++answered;
            }
            m_lastLatency = tr("Ответили %1 из %2").arg(answered).arg(asked);
        } else if (previous == Test::Kind::Speed && !speed && m_list->servers()->order() == ServerModel::Order::Download) {
            m_list->servers()->reset(m_backend->servers());
            m_list->scrollToTop();
        }

        if (latency) {
            m_latency->setRunning(test.stopping ? tr("Останавливаем") : tr("Остановить проверку"),
                                  test.total > 0 ? tr("%1 из %2").arg(test.done).arg(test.total) : tr("готовимся"), test.done, test.total);
        } else {
            m_latency->setIdle();
            m_latency->setDetail(m_lastLatency.isEmpty() ? tr("Все серверы в списке") : m_lastLatency);
        }
        if (speed) {
            m_speed->setRunning(test.stopping ? tr("Останавливаем") : tr("Остановить проверку"), test.live.isEmpty() ? test.target : test.live, 0, 0);
        } else {
            m_speed->setIdle();
            const QString result = chosen.isEmpty() ? QString() : chosen.first().speed;
            m_speed->setDetail(name.isEmpty() ? tr("Выберите сервер") : result.isEmpty() ? name : result);
        }
        m_latency->setEnabled(latency ? !test.stopping : !speed && m_list->servers()->rowCount() > 0);
        m_speed->setEnabled(!latency && !(speed && test.stopping) && !name.isEmpty());
    }

    void Home::applySort(bool byDownload) {
        auto *model = m_list->servers();
        const auto order = byDownload ? ServerModel::Order::Download : ServerModel::Order::Latency;
        if (model->order() != order) model->setOrder(order);
        m_list->scrollToTop();
        m_sort->setToolTip(byDownload ? tr("Сортировка по скорости загрузки ↓") : tr("Сортировка по пингу ↑"));
        m_sort->setAccessibleDescription(m_sort->toolTip());
    }

    void Home::openSortMenu() {
        auto *menu = makeMenu(this);
        const bool download = m_list->servers()->order() == ServerModel::Order::Download;
        const auto add = [this, menu, download](const QString &text, bool byDownload) {
            const auto &c = colors();
            const auto icon = download == byDownload ? QIcon(glyphPixmap(Glyph::Check, 18, c.accentText, devicePixelRatioF())) : QIcon();
            menu->addAction(icon, text, this, [this, byDownload] { applySort(byDownload); });
        };
        add(tr("Пинг по возрастанию"), false);
        add(tr("Скорость загрузки по убыванию"), true);
        menu->popup(m_sort->mapToGlobal(QPoint(0, m_sort->height() + 4)));
    }

    void Home::openSwitcher() {
        auto *menu = makeMenu(this);
        menu->setMinimumWidth(m_subscription->width());
        const auto &c = colors();
        const qreal ratio = devicePixelRatioF();
        const Status status = m_backend->status();
        for (const auto &subscription : m_backend->subscriptions()) {
            const bool shown = subscription.id == m_backend->subscription();
            const bool running = status.link != Link::Off && status.subscription == subscription.name;
            QString text = subscription.name + QStringLiteral("  ·  ") + plural(subscription.servers, tr("сервер"), tr("сервера"), tr("серверов"));
            if (running) text += tr("  ·  подключена");
            text.replace('&', "&&");
            auto *action = menu->addAction(QIcon(glyphPixmap(shown ? Glyph::Check : !subscription.remote ? Glyph::Folder : Glyph::Link, 18, shown ? c.accentText : c.faint, ratio)), text);
            connect(action, &QAction::triggered, this, [this, id = subscription.id] { m_backend->showSubscription(id); });
        }
        menu->addSeparator();
        menu->addAction(QIcon(glyphPixmap(Glyph::Plus, 18, c.muted, ratio)), tr("Добавить подписку"), this, [this] { m_backend->addSubscription(); });
        menu->popup(m_subscription->mapToGlobal(QPoint(0, m_subscription->height() + 4)));
    }

    static void editSchedule(QWidget *parent, Backend *backend, const Subscription &subscription) {
        auto *dialog = new QDialog(parent);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setObjectName("fenosaDialog");
        dialog->setWindowTitle(Home::tr("Автообновление"));
        auto *box = new QVBoxLayout(dialog);
        box->setContentsMargins(24, 20, 24, 20);
        box->setSpacing(14);
        box->addWidget(makeLabel(Home::tr("Автообновление"), "heading", dialog));
        auto *name = makeLabel({}, "muted", dialog);
        name->setTextFormat(Qt::PlainText);
        name->setText(name->fontMetrics().elidedText(subscription.name, Qt::ElideRight, 406));
        box->addWidget(name);

        const auto initial = subscription.schedule;
        const auto check = [dialog](const QString &text, bool on) {
            auto *item = new QCheckBox(text, dialog);
            item->setChecked(on);
            return item;
        };
        auto *periodic = check(Home::tr("Обновлять каждые"), initial.enabled);
        auto *minutes = new QLineEdit(QString::number(initial.minutes), dialog);
        minutes->setAccessibleName(Home::tr("Интервал обновления в минутах"));
        minutes->setValidator(new QIntValidator(5, 525600, minutes));
        minutes->setMaxLength(6);
        minutes->setFixedWidth(96);
        auto *interval = new QHBoxLayout;
        interval->addWidget(periodic);
        interval->addWidget(minutes);
        interval->addWidget(makeLabel(Home::tr("мин"), "muted", dialog));
        interval->addStretch();
        box->addLayout(interval);
        auto *hint = makeLabel({}, "muted", dialog);
        box->addWidget(hint);
        auto *refresh = check(Home::tr("Обновлять подписку при запуске"), initial.refreshOnStart);
        auto *ping = check(Home::tr("Проверять пинг при запуске"), initial.pingOnStart);
        auto *after = check(Home::tr("Проверять пинг после каждого обновления"), initial.pingAfterRefresh);
        auto *rules = check(Home::tr("Обновлять правила провайдера"), initial.importRules);
        rules->setToolTip(Home::tr("Если правила не пришли со списком серверов, Feno запросит их отдельно у провайдера. При отключении сохранятся загруженные правила."));
        for (auto *option : {refresh, ping, after, rules}) box->addWidget(option);
        if (initial.removesUnavailable) {
            auto *warning = makeLabel(Home::tr("Серверы, которые не ответят на проверку, удалятся из списка: так настроена эта подписка."), "muted", dialog);
            warning->setWordWrap(true);
            warning->setVisible(after->isChecked());
            QObject::connect(after, &QCheckBox::toggled, warning, &QWidget::setVisible);
            box->addWidget(warning);
        }
        auto *actions = new QHBoxLayout;
        auto *cancel = new QPushButton(Home::tr("Отмена"), dialog);
        auto *save = new QPushButton(Home::tr("Сохранить"), dialog);
        save->setObjectName("primary");
        save->setDefault(true);
        actions->addStretch();
        actions->addWidget(cancel);
        actions->addWidget(save);
        box->addSpacing(4);
        box->addLayout(actions);
        const auto validate = [periodic, minutes, hint, save] {
            const bool enabled = periodic->isChecked();
            minutes->setEnabled(enabled);
            const int n = minutes->text().toInt();
            const bool valid = n >= 5 && n <= 525600;
            save->setEnabled(!enabled || valid);
            hint->setText(!enabled ? Home::tr("Расписание выключено. Действия при запуске независимы.")
                          : !valid ? Home::tr("Введите от 5 до 525600 минут.")
                          : Home::tr("Интервал — %1 ч %2 мин. Минимум 5 минут.").arg(n / 60).arg(n % 60));
        };
        QObject::connect(periodic, &QCheckBox::toggled, dialog, validate);
        QObject::connect(minutes, &QLineEdit::textChanged, dialog, validate);
        validate();
        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(save, &QPushButton::clicked, dialog, &QDialog::accept);
        QObject::connect(dialog, &QDialog::accepted, backend, [=, id = subscription.id] {
            auto edited = initial;
            edited.enabled = periodic->isChecked();
            if (edited.enabled) edited.minutes = minutes->text().toInt();
            edited.refreshOnStart = refresh->isChecked();
            edited.pingOnStart = ping->isChecked();
            edited.pingAfterRefresh = after->isChecked();
            edited.importRules = rules->isChecked();
            backend->setUpdateSchedule(id, edited);
        });
        dialog->setMinimumWidth(466);
        dialog->setStyleSheet(Theme::instance()->sheet());
        dialog->open();
        QTimer::singleShot(0, dialog, [dialog] { dialog->resize(dialog->sizeHint()); });
    }

    void Home::openSubscriptionMenu() {
        const auto list = m_backend->subscriptions();
        const auto it = std::ranges::find(list, m_backend->subscription(), &Subscription::id);
        if (it == list.end()) return;
        const Subscription subscription = *it;
        const auto &c = colors();
        const qreal ratio = devicePixelRatioF();
        const auto icon = [&](Glyph glyph, const QColor &ink) { return QIcon(glyphPixmap(glyph, 18, ink, ratio)); };
        auto *menu = makeMenu(this);
        if (subscription.remote) {
            auto *refresh = menu->addAction(icon(Glyph::Refresh, c.muted), tr("Обновить"), this, [this, subscription] { m_backend->refreshSubscription(subscription.id); });
            refresh->setEnabled(!subscription.updating);
            auto *schedule = menu->addAction(icon(Glyph::Clock, c.muted), tr("Автообновление…"), this, [this, subscription] {
                editSchedule(window(), m_backend, subscription);
            });
            schedule->setEnabled(!subscription.updating);
        }
        menu->addAction(icon(Glyph::Edit, c.muted), tr("Переименовать"), this, [this, subscription] {
            QInputDialog dialog(window());
            dialog.setObjectName("fenosaDialog");
            dialog.setStyleSheet(Theme::instance()->sheet());
            dialog.setWindowTitle(tr("Переименовать"));
            dialog.setLabelText(tr("Название подписки"));
            dialog.setTextValue(subscription.name);
            dialog.setOkButtonText(tr("Сохранить"));
            dialog.setCancelButtonText(tr("Отмена"));
            dialog.resize(380, dialog.sizeHint().height());
            const QPointer<Home> guard(this);
            const bool accepted = dialog.exec() == QDialog::Accepted;
            const QString name = dialog.textValue().trimmed();
            if (guard && accepted && !name.isEmpty() && name != subscription.name) m_backend->renameSubscription(subscription.id, name);
        });
        if (subscription.remote) {
            auto *device = menu->addAction(icon(subscription.sendsDeviceId ? Glyph::Check : Glyph::Device, subscription.sendsDeviceId ? c.accentText : c.muted),
                                           tr("Передавать ID устройства (HWID)"), this,
                                           [this, subscription] { m_backend->setSendsDeviceId(subscription.id, !subscription.sendsDeviceId); });
            device->setToolTip(tr("Код этого компьютера. Некоторые провайдеры выдают серверы только с ним."));
        }
        menu->addSeparator();
        menu->addAction(icon(Glyph::Trash, c.bad), tr("Удалить подписку…"), this, [this, subscription] { m_backend->removeSubscription(subscription.id); });
        menu->popup(m_more->mapToGlobal(QPoint(0, m_more->height() + 4)));
    }
} // namespace Fenosa
