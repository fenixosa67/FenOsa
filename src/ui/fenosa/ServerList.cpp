// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/ServerList.h"
#include "include/ui/fenosa/Style.h"
#include "include/ui/fenosa/Widgets.h"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <climits>
#include <cmath>
#include <numbers>

namespace Fenosa {
    QString latencyText(int latency) {
        if (latency > 0) return QCoreApplication::translate("Fenosa", "%1 мс").arg(latency);
        if (latency == -1) return QCoreApplication::translate("Fenosa", "нет ответа");
        if (latency == -2) return QCoreApplication::translate("Fenosa", "доступен");
        if (latency == -3) return QCoreApplication::translate("Fenosa", "не было сети");
        return QStringLiteral("—");
    }

    QColor latencyColor(int latency) {
        const auto &c = colors();
        if (latency > 0) return latency < 150 ? c.good : latency < 350 ? c.fair : c.slow;
        return latency == -1 ? c.bad : latency == -2 ? c.good : c.faint;
    }

    // ---- ServerModel ----

    void ServerModel::arrange() {
        m_rows.clear();
        m_rows.reserve(m_servers.size());
        const auto words = m_query.split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < m_servers.size(); ++i) {
            const auto &server = m_servers[i];
            const bool match = std::ranges::all_of(words, [&](const QString &word) {
                return server.name.contains(word, Qt::CaseInsensitive) || flagCode(server.flag).compare(word, Qt::CaseInsensitive) == 0;
            });
            if (match) m_rows.append(i);
        }
        const auto weight = [](int latency) { return latency > 0 ? latency : latency == -2 ? INT_MAX - 3 : latency == 0 ? INT_MAX - 2 : INT_MAX - 1; };
        std::ranges::stable_sort(m_rows, [&](int a, int b) {
            const auto &x = m_servers[a];
            const auto &y = m_servers[b];
            // Favourites are pinned above the rest in any order, sorted among themselves. Ties keep the provider's order.
            if (x.favorite != y.favorite) return x.favorite;
            if (m_order == Order::Download)
                return std::max(0.0, x.downloadBps) > std::max(0.0, y.downloadBps);
            return weight(x.latency) < weight(y.latency);
        });
        m_rowOf.clear();
        m_rowOf.reserve(m_rows.size());
        for (int row = 0; row < m_rows.size(); ++row) m_rowOf.insert(m_servers.at(m_rows.at(row)).id, row);
    }

    void ServerModel::reset(const QList<Server> &servers) {
        beginResetModel();
        m_servers = servers;
        m_tags.clear();
        m_byId.clear();
        for (int i = 0; i < m_servers.size(); ++i) m_byId.insert(m_servers[i].id, i);
        arrange();
        endResetModel();
    }

    void ServerModel::update(const QList<Server> &servers) {
        // Rows keep their places while results come in, or they would jump from under the pointer.
        for (const auto &server : servers) {
            const auto it = m_byId.constFind(server.id);
            if (it == m_byId.cend()) continue;
            m_servers[*it] = server;
            m_tags.remove(server.id);
        }
        if (servers.size() > 32) {
            if (!m_rows.isEmpty()) emit dataChanged(index(0), index(static_cast<int>(m_rows.size()) - 1));
            return;
        }
        for (const auto &server : servers)
            if (const int row = rowOf(server.id); row >= 0) emit dataChanged(index(row), index(row));
    }

    void ServerModel::setPending(const QList<int> &ids) {
        if (ids.isEmpty() && m_pending.isEmpty()) return;
        m_pending = QSet<int>(ids.cbegin(), ids.cend());
        if (!m_rows.isEmpty()) emit dataChanged(index(0), index(rowCount() - 1));
        emit pendingChanged();
    }

    void ServerModel::settle(const QList<int> &ids) {
        // The backend sends the new row data immediately after this signal.
        if (m_pending.isEmpty()) return;
        for (int id : ids) m_pending.remove(id);
        if (m_pending.isEmpty()) emit pendingChanged();
    }

    void ServerModel::setQuery(const QString &query) {
        if (query == m_query) return;
        beginResetModel();
        m_query = query;
        arrange();
        endResetModel();
    }

    void ServerModel::setOrder(Order order) {
        beginResetModel();
        m_order = order;
        arrange();
        endResetModel();
    }

    void ServerModel::setStatus(const Status &status, int chosen) {
        const bool same = status.link == m_status.link && status.serverId == m_status.serverId && status.proof == m_status.proof && chosen == m_chosen;
        m_status = status;
        m_chosen = chosen;
        if (!same && !m_rows.isEmpty()) emit dataChanged(index(0), index(static_cast<int>(m_rows.size()) - 1));
    }

    const QList<ServerTag> &ServerModel::tags(int id) const {
        auto known = m_tags.find(id);
        if (known == m_tags.end()) known = m_tags.insert(id, m_tagSource ? m_tagSource(id) : QList<ServerTag>());
        return *known;
    }

    int ServerModel::rowOf(int id) const {
        return m_rowOf.value(id, -1);
    }

    QList<int> ServerModel::shownIds() const {
        QList<int> ids;
        ids.reserve(m_rows.size());
        for (const int row : m_rows) ids.append(m_servers[row].id);
        return ids;
    }

    QVariant ServerModel::data(const QModelIndex &index, int role) const {
        if (!index.isValid() || index.row() >= m_rows.size()) return {};
        const auto &server = at(index.row());
        switch (role) {
            case Qt::DisplayRole: return server.name;
            case Qt::ToolTipRole:
                if (pending(server.id)) return tr("Проверяем задержку…");
                if (server.latency == -1) return tr("Проверка не получила ответа. Сервер может быть выключен, а может не отвечать именно на проверку.");
                if (server.latency == -2) return tr("До сервера достучались, но скорость ответа не измерена.");
                if (server.latency == -3) return tr("Во время проверки на компьютере не было сети.");
                return {};
            case Qt::AccessibleTextRole: {
                QStringList parts = {server.name, pending(server.id) ? tr("проверяем задержку") : server.latency == 0 ? tr("не проверялся") : latencyText(server.latency)};
                if (server.favorite) parts << tr("в избранном");
                if (server.id == m_status.serverId && m_status.link == Link::On && m_status.proof == Proof::Answered) parts << tr("подключён");
                else if (server.id == m_chosen) parts << tr("выбран");
                for (const auto &tag : tags(server.id)) parts << tag.text;
                return parts.join(", ");
            }
            default: return {};
        }
    }

    // ---- ServerDelegate ----

    QRect ServerDelegate::heartRect(const QRect &row) { return {row.right() - 48, row.center().y() - 17, 36, 36}; }

    // "VLESS · WS · TLS · Подключён". The state keeps its place when the line is too long, the words before it give way.
    static void drawDetails(QPainter &p, const QRectF &line, const QList<ServerTag> &tags, const QString &note, bool isWarning) {
        const auto &c = colors();
        const QFont small = Fenosa::font(12, QFont::Medium);
        const QFontMetricsF metrics(small);
        const QString gap = QStringLiteral(" · ");
        const qreal gapWidth = metrics.horizontalAdvance(gap);
        const qreal noteWidth = note.isEmpty() ? 0 : metrics.horizontalAdvance(note) + 1;
        const qreal end = line.right() - (note.isEmpty() ? 0 : noteWidth + gapWidth);
        p.setFont(small);
        qreal x = line.x();
        const auto put = [&](const QString &text, const QColor &ink) {
            if (x > line.x()) {
                p.setPen(c.faint);
                p.drawText(QRectF(x, line.y(), gapWidth + 1, line.height()), Qt::AlignVCenter | Qt::AlignLeft, gap);
                x += gapWidth;
            }
            p.setPen(ink);
            const QString fitting = metrics.elidedText(text, Qt::ElideRight, line.right() - x);
            p.drawText(QRectF(x, line.y(), line.right() - x, line.height()), Qt::AlignVCenter | Qt::AlignLeft, fitting);
            x += metrics.horizontalAdvance(fitting);
        };
        for (const auto &tag : tags) {
            const qreal width = metrics.horizontalAdvance(tag.text) + 1;
            if (x + (x > line.x() ? gapWidth : 0) + width > end) break;
            using Kind = ServerTag::Kind;
            const bool isReality = tag.text == QLatin1String("REALITY");
            put(tag.text, tag.kind == Kind::Protocol ? c.muted : tag.kind == Kind::Transport ? c.faint : tag.kind == Kind::Format ? c.fair : isReality ? c.good : c.linked);
        }
        if (!note.isEmpty()) put(note, isWarning ? c.fair : c.accentText);
    }

    void ServerDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const {
        const auto *view = static_cast<const ServerList *>(option.widget);
        const auto *model = view->servers();
        const auto &server = model->at(index.row());
        const auto &status = model->status();
        const auto &c = colors();
        QPainter &p = *painter;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);

        const QRectF row = QRectF(option.rect).adjusted(0, 1, -4, -1);
        const bool hot = option.state.testFlag(QStyle::State_MouseOver);
        const bool running = server.id == status.serverId && status.link != Link::Off;
        const bool chosen = server.id == model->chosen();
        p.setPen(Qt::NoPen);
        if (running || chosen || hot) {
            p.setBrush(running || chosen ? c.accentSoft : c.hover);
            p.drawRoundedRect(row, 12, 12);
        }
        if (running || chosen) {
            p.setBrush(c.accent);
            p.drawRoundedRect(QRectF(row.x() + 5, row.center().y() - 10, 3, 20), 1.5, 1.5);
        }
        if (option.state.testFlag(QStyle::State_HasFocus) && view->hasFocus() && view->window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
            p.setPen(QPen(c.accent, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(row.adjusted(1, 1, -1, -1), 11, 11);
        }

        drawFlag(p, server.flag, QRectF(row.x() + 20, row.center().y() - 11, 32, 22));

        const QRect heart = heartRect(option.rect);
        const bool overHeart = view->heartHovered(index.row());
        if (overHeart) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.hover);
            p.drawRoundedRect(heart, 11, 11);
        }
        drawGlyph(p, server.favorite ? Glyph::HeartFull : Glyph::Heart, QRectF(heart.center().x() - 9, heart.center().y() - 9, 19, 19),
                  server.favorite || overHeart ? c.heart : hot || chosen ? c.muted : c.faint);

        // Latency: bars for a glance, the number for detail.
        qreal right = heart.left() - 10;
        if (model->pending(server.id)) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            for (int i = 0; i < 3; ++i)
                p.drawEllipse(QPointF(right - 30 + 10 * i, row.center().y() + view->dotOffset(i)), 2.8, 2.8);
            right -= 78;
        } else {
            const QColor ink = latencyColor(server.latency);
            const QString text = latencyText(server.latency);
            const QFont number = Fenosa::font(13, server.latency > 0 ? QFont::DemiBold : QFont::Normal, true);
            p.setFont(number);
            p.setPen(ink);
            const bool measured = server.latency > 0;
            if (measured) {
                const int bars = server.latency < 80 ? 4 : server.latency < 150 ? 3 : server.latency < 350 ? 2 : 1;
                for (int i = 0; i < 4; ++i) {
                    const qreal h = 4 + 3.4 * i;
                    p.setPen(Qt::NoPen);
                    p.setBrush(i < bars ? ink : c.strokeStrong);
                    p.drawRoundedRect(QRectF(right - 18 + i * 5, row.center().y() + 7 - h, 3.2, h), 1.4, 1.4);
                }
                p.setPen(ink);
            }
            const qreal width = std::max(64.0, QFontMetricsF(number).horizontalAdvance(text) + 2);
            const qreal end = measured ? right - 26 : right;
            p.drawText(QRectF(end - width, row.y(), width, row.height()), Qt::AlignVCenter | Qt::AlignRight, text);
            right = end - width - 14;
        }

        if (!server.speed.isEmpty() && row.width() > 460) {
            const QFont small = Fenosa::font(12.5, QFont::Normal, true);
            const qreal w = QFontMetricsF(small).horizontalAdvance(server.speed) + 2;
            p.setFont(small);
            p.setPen(c.muted);
            p.drawText(QRectF(right - w, row.y(), w, row.height()), Qt::AlignVCenter | Qt::AlignRight, server.speed);
            right -= w + 14;
        }

        const qreal x = row.x() + 64;
        const QFont name = Fenosa::font(14.5, running || chosen ? QFont::DemiBold : QFont::Medium);
        const QString note = !running ? (chosen ? tr("Выбран") : QString())
                             : status.link == Link::Connecting ? tr("Подключаемся…")
                             : status.link == Link::Stopping   ? tr("Отключаемся…")
                             : status.proof == Proof::Checking ? tr("Проверяем ответ…")
                             : status.proof == Proof::Silent   ? (status.mode == Mode::SystemProxy ? tr("Прокси не ответил") : tr("Нет ответа"))
                                                               : tr("Подключён");
        const auto &tags = model->tags(server.id);
        const bool twoLines = !note.isEmpty() || !tags.isEmpty();
        p.setFont(name);
        p.setPen(c.text);
        p.drawText(QRectF(x, row.y() + (twoLines ? 7 : 0), right - x, twoLines ? 20 : row.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(name).elidedText(server.name, Qt::ElideRight, right - x));
        if (twoLines) drawDetails(p, QRectF(x, row.y() + 27, right - x, 16), tags, note, running && status.link == Link::On && status.proof == Proof::Silent);
        p.restore();
    }

    // ---- ServerList ----

    ServerList::ServerList(QWidget *parent) : QListView(parent), m_model(new ServerModel(this)) {
        setModel(m_model);
        setItemDelegate(new ServerDelegate(this));
        setUniformItemSizes(true);
        setMouseTracking(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        verticalScrollBar()->setSingleStep(ServerDelegate::rowHeight / 2);
        setSelectionMode(QAbstractItemView::NoSelection);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setAccessibleName(tr("Серверы"));
        setObjectName("servers");
        m_wave.setInterval(33);
        connect(m_model, &ServerModel::pendingChanged, this, &ServerList::syncWave);
        connect(Theme::instance(), &Theme::animationsChanged, this, &ServerList::syncWave);
        connect(&m_wave, &QTimer::timeout, this, [this] {
            m_frame = (m_frame + 1) % 30;
            viewport()->update(viewport()->width() - 100, 0, 48, viewport()->height());
        });
    }

    qreal ServerList::dotOffset(int dot) const {
        return m_wave.isActive() ? -3.5 * std::sin((m_frame - dot * 5) * 2 * std::numbers::pi / 30) : 0;
    }

    void ServerList::syncWave() {
        if (isVisible() && !window()->isMinimized() && m_model->hasPending() && animationsEnabled()) m_wave.start();
        else m_wave.stop();
    }

    void ServerList::showEvent(QShowEvent *event) {
        QListView::showEvent(event);
        syncWave();
    }

    void ServerList::hideEvent(QHideEvent *event) {
        m_wave.stop();
        QListView::hideEvent(event);
    }

    void ServerList::setEmptyText(const QString &title, const QString &detail) {
        m_emptyTitle = title;
        m_emptyDetail = detail;
        viewport()->update();
    }

    void ServerList::paintEvent(QPaintEvent *event) {
        QListView::paintEvent(event);
        if (m_model->rowCount() > 0 || m_emptyTitle.isEmpty()) return;
        const auto &c = colors();
        QPainter p(viewport());
        const QRectF r(24, 0, viewport()->width() - 48, viewport()->height());
        const qreal y = std::max(12.0, r.height() / 2 - 30);
        p.setPen(c.text);
        p.setFont(Fenosa::font(15, QFont::DemiBold));
        p.drawText(QRectF(r.x(), y, r.width(), 24), Qt::AlignCenter, m_emptyTitle);
        p.setPen(c.muted);
        p.setFont(Fenosa::font(13));
        p.drawText(QRectF(r.x(), y + 26, r.width(), 40), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_emptyDetail);
    }

    void ServerList::mouseMoveEvent(QMouseEvent *event) {
        const QModelIndex index = indexAt(event->position().toPoint());
        const int heart = index.isValid() && ServerDelegate::heartRect(visualRect(index)).contains(event->position().toPoint()) ? index.row() : -1;
        if (heart != m_heart) {
            m_heart = heart;
            viewport()->update();
        }
        viewport()->setCursor(index.isValid() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        QListView::mouseMoveEvent(event);
    }

    void ServerList::leaveEvent(QEvent *event) {
        m_heart = -1;
        QListView::leaveEvent(event);
        viewport()->update();
    }

    void ServerList::mouseReleaseEvent(QMouseEvent *event) {
        const QModelIndex index = indexAt(event->position().toPoint());
        QListView::mouseReleaseEvent(event);
        // Press and release on the same row, so a cancelled click does nothing.
        if (event->button() != Qt::LeftButton || !index.isValid() || index != currentIndex()) return;
        const auto &server = m_model->at(index.row());
        if (ServerDelegate::heartRect(visualRect(index)).contains(event->position().toPoint())) emit favoriteToggled(server.id, !server.favorite);
        else emit picked(server.id);
    }

    void ServerList::keyPressEvent(QKeyEvent *event) {
        const QModelIndex index = currentIndex();
        if (index.isValid() && !event->isAutoRepeat()) {
            const auto &server = m_model->at(index.row());
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) return emit picked(server.id);
            if (event->key() == Qt::Key_Insert) return emit favoriteToggled(server.id, !server.favorite);
        }
        QListView::keyPressEvent(event);
    }

    void ServerList::contextMenuEvent(QContextMenuEvent *event) {
        const QModelIndex index = event->reason() == QContextMenuEvent::Mouse ? indexAt(event->pos()) : currentIndex();
        if (!index.isValid()) return;
        const Server server = m_model->at(index.row());
        const auto &status = m_model->status();
        const auto &c = colors();
        const qreal ratio = devicePixelRatioF();
        const auto icon = [&](Glyph glyph) { return QIcon(glyphPixmap(glyph, 18, c.muted, ratio)); };
        auto *menu = makeMenu(this);
        const bool running = server.id == status.serverId && status.link != Link::Off;
        auto *pick = menu->addAction(icon(Glyph::Power), status.link == Link::Off ? tr("Выбрать") : tr("Переключиться на этот сервер"), this, [this, id = server.id] { emit picked(id); });
        pick->setEnabled(!running);
        menu->addAction(icon(Glyph::Edit), tr("Посмотреть конфигурацию…"), this,
                        [this, id = server.id] { emit configWanted(id); });
        menu->addAction(icon(server.favorite ? Glyph::HeartFull : Glyph::Heart), server.favorite ? tr("Убрать из избранного") : tr("В избранное"), this,
                        [this, server] { emit favoriteToggled(server.id, !server.favorite); });
        menu->addSeparator();
        menu->addAction(icon(Glyph::Signal), tr("Проверить задержку"), this, [this, id = server.id] { emit latencyWanted(id); });
        menu->addAction(icon(Glyph::Gauge), tr("Проверить скорость"), this, [this, id = server.id] { emit speedWanted(id); });
        menu->popup(event->reason() == QContextMenuEvent::Mouse ? event->globalPos() : viewport()->mapToGlobal(visualRect(index).center()));
    }
} // namespace Fenosa
