// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>

// What the settings of Hysteria may be, and how the spellings of other clients become the core's.
namespace Configs {
    inline const QStringList hysteriaProfiles{QStringLiteral("standard"), QStringLiteral("conservative"), QStringLiteral("aggressive")};
    inline const QStringList hysteriaDisguises{QStringLiteral("salamander"), QStringLiteral("gecko")};

    // "2000-3000" and "2000" become "2000:3000" and "2000:2000".
    QStringList HysteriaPorts(const QStringList &items);

    // Other clients count in seconds, the core wants a unit.
    bool IsBareHysteriaHop(const QString &time);
    QString HysteriaHop(const QString &time);

    // Empty for the words that mean none.
    QString HysteriaDisguiseName(const QString &name);

    namespace Checks {
        // A port or a range, of which either end may be missing.
        QString HysteriaPort(const QString &item);
        QString HysteriaPortOrder(const QString &item);

        // Of hopping: the core finds these out only when it dials.
        QString HysteriaHopLeast(const QString &interval);
        QString HysteriaHopOrder(const QString &interval, const QString &longest);
        QString HysteriaHopIgnored(const QString &interval, const QString &longest);

        QString HysteriaPacketSizes(int least, int most);
        QString HysteriaAuth(const QString &type, const QString &auth);
    }
} // namespace Configs
