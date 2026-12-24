// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/Profile.h"

#include "include/base/Countries.h"
#include "include/base/Text.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>

namespace Configs {
    Profile::Profile(Configs::Server *settings, const QString &kind) : type(kind), outbound(settings) {}

    void Profile::SetLatency(int ms) {
        latency = ms;
        latency_at = ms != 0 ? QDateTime::currentSecsSinceEpoch() : 0;
    }

    void Profile::ClearTestResults() {
        SetLatency(0);
        for (auto *result : {&dl_speed, &ul_speed, &ip_out, &test_country}) result->clear();
    }

    QList<std::shared_ptr<Profile>> WithoutRepeats(const QList<std::shared_ptr<Profile>> &profiles) {
        QSet<QString> seen;
        QList<std::shared_ptr<Profile>> first;
        for (const auto &profile : profiles) {
            const auto settings = profile->outbound->jsonLink(true);
            if (seen.contains(settings)) continue;
            seen.insert(settings);
            first << profile;
        }
        return first;
    }

    double BitsPerSecond(const QString &speed) {
        if (speed == QLatin1String("N/A")) return -1;
        for (const auto &[unit, bits] : {std::pair{"Kbps", 1e3}, std::pair{"Mbps", 1e6}, std::pair{"Gbps", 1e9}})
            if (speed.endsWith(QLatin1String(unit), Qt::CaseInsensitive)) return speed.chopped(4).toDouble() * bits;
        return 0;
    }
}
