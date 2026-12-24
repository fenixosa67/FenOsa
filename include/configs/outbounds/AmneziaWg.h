// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QUrlQuery>

#include "include/validation/Validation.h"

namespace Configs {
    // What AmneziaWG adds to WireGuard so that its packets are not told by their size and first bytes.
    class AmneziaWg {
    public:
        bool enable_amnezia = false;
        // Packets of random bytes before a handshake: how many and how long.
        int jc = 0;
        int jmin = 0;
        int jmax = 0;
        // Bytes put before each of the four kinds of messages, and the number that such a message begins with.
        int s1 = 0;
        int s2 = 0;
        int s3 = 0;
        int s4 = 0;
        QString h1;
        QString h2;
        QString h3;
        QString h4;
        // Packets made after a pattern, also before a handshake.
        QString i1;
        QString i2;
        QString i3;
        QString i4;
        QString i5;

        // Since version 3.0. All but the key are a number or a range such as 22-30.
        QString header_protection_key;
        QString content_padding_addition;
        QString rekey_after_time;
        QString rekey_timeout;
        QString reject_after_time;
        QString keepalive_timeout;
        QString max_handshake_attempts;
        // Since version 3.1.
        bool random_trailers = false;
        bool disable_cookies = false;

        // The usual name of a setting, which other programs write in any letter case and without the underscores. Empty when there is none.
        [[nodiscard]] static QString amneziaName(const QString &spelling);
        [[nodiscard]] static const QStringList &amneziaNames();

        // One setting out of a file or a link, by its usual name. Remarks call it `shown`.
        void takeAmnezia(const QString &name, const QString &text, const QString &shown);
        // Any of these settings turns the whole on.
        void readAmnezia(const QJsonObject &from);
        // For profiles and for the core. Empty while it is off.
        [[nodiscard]] QJsonObject amneziaSettings() const;
        void writeAmnezia(QUrlQuery &into) const;
        void checkAmnezia(Validation::Issues &into) const;

        [[nodiscard]] QList<QString *> signatures() { return {&i1, &i2, &i3, &i4, &i5}; }
        // Import only: a tag of version 1.5 that the core does not know. The prefix stands before the names in remarks.
        void replaceCounterTags(const QString &prefix);
        // What is wrong with a pattern for a packet, counter tags aside.
        [[nodiscard]] static QString signatureProblem(const QString &pattern);
    };

    // A number, "n", "a-b" or {"from": a, "to": b} as the first two.
    QString RangeFromJson(const QJsonValue &value);
} // namespace Configs
