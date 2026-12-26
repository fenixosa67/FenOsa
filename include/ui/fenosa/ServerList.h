// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"

#include <QAbstractListModel>
#include <QHash>
#include <QListView>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTimer>

#include <functional>

namespace Fenosa {
    // The shown subscription, searched and sorted. Rows hold ids; the view paints only what is visible.
    class ServerModel final : public QAbstractListModel {
        Q_OBJECT

    public:
        using QAbstractListModel::QAbstractListModel;

        void reset(const QList<Server> &servers);
        void update(const QList<Server> &servers);
        void setPending(const QList<int> &ids);
        void settle(const QList<int> &ids);
        bool pending(int id) const { return m_pending.contains(id); }
        bool hasPending() const { return !m_pending.isEmpty(); }
        void setQuery(const QString &query);
        enum class Order { Latency, Download };
        void setOrder(Order order);
        Order order() const { return m_order; }
        void setStatus(const Status &status, int chosen);

        int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : static_cast<int>(m_rows.size()); }
        QVariant data(const QModelIndex &index, int role) const override;

        const Server &at(int row) const { return m_servers[m_rows[row]]; }
        int rowOf(int id) const;
        int total() const { return static_cast<int>(m_servers.size()); }
        QList<int> shownIds() const;
        const Status &status() const { return m_status; }
        int chosen() const { return m_chosen; }
        void setTagSource(std::function<QList<ServerTag>(int id)> source) { m_tagSource = std::move(source); }
        const QList<ServerTag> &tags(int id) const;

    signals:
        void pendingChanged();

    private:
        void arrange();

        QSet<int> m_pending;
        std::function<QList<ServerTag>(int)> m_tagSource;
        mutable QHash<int, QList<ServerTag>> m_tags; // of the rows that were on screen

        QList<Server> m_servers;
        QHash<int, int> m_byId;
        QHash<int, int> m_rowOf;
        QList<int> m_rows;
        QString m_query;
        Order m_order = Order::Latency;
        Status m_status;
        int m_chosen = -1;
    };

    class ServerDelegate final : public QStyledItemDelegate {
        Q_OBJECT

    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        static constexpr int rowHeight = 54;
        static QRect heartRect(const QRect &row);

        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {240, rowHeight}; }
    };

    class ServerList final : public QListView {
        Q_OBJECT

    public:
        explicit ServerList(QWidget *parent = nullptr);
        ServerModel *servers() const { return m_model; }
        qreal dotOffset(int dot) const;
        bool heartHovered(int row) const { return m_heart == row; }
        void setEmptyText(const QString &title, const QString &detail);

    signals:
        void picked(int id);
        void favoriteToggled(int id, bool on);
        void latencyWanted(int id);
        void speedWanted(int id);
        void configWanted(int id);

    protected:
        void showEvent(QShowEvent *event) override;
        void hideEvent(QHideEvent *event) override;
        void paintEvent(QPaintEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void mouseReleaseEvent(QMouseEvent *event) override;
        void leaveEvent(QEvent *event) override;
        void keyPressEvent(QKeyEvent *event) override;
        void contextMenuEvent(QContextMenuEvent *event) override;

    private:
        void syncWave();
        QTimer m_wave;
        int m_frame = 0;
        ServerModel *m_model;
        int m_heart = -1;
        QString m_emptyTitle;
        QString m_emptyDetail;
    };

    // "42 мс", "нет ответа"… and the colour it deserves.
    QString latencyText(int latency);
    QColor latencyColor(int latency);
} // namespace Fenosa
