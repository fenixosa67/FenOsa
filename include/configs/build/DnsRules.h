// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Who answers one kind of queries. When there are several servers they race for it; the first one
    // keeps the plain tag, other parts of the configuration refer to it.
    struct DnsRole {
        QString tag;
        QStringList servers;
        bool isWithoutIPv6 = false;

        DnsRole(const QString &tag, qsizetype serverCount, bool isWithoutIPv6);
        [[nodiscard]] DnsRole withIPv6() const;
    };

    // The rules of the DNS section. The first ones answer on their own authority (fixed addresses,
    // tunnels, blocked sites) and stand before everything that follows the routing set.
    class DnsRules {
    public:
        enum class Place { First, Then };

        void add(Place place, const QJsonObject &rule) { listAt(place).append(rule); }
        void send(Place place, const QJsonObject &conditions, const DnsRole &role);
        void sendSites(Place place, const Selectors &selectors, const DnsRole &role, const QJsonObject &conditions = {});

        [[nodiscard]] QJsonArray all() const;

    private:
        QJsonArray &listAt(Place place) { return place == Place::First ? first_ : then_; }

        QJsonArray first_;
        QJsonArray then_;
        int races_ = 0;
    };
} // namespace Configs::Building
