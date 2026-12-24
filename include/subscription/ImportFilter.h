// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <optional>

namespace Configs {
    class Profile;
    struct SubscriptionOptions;
}

// Which servers of a subscription its group takes in.
namespace Subscription {
    // "HK,JP" keeps servers of these countries only, "!RU" removes one country. "UK" means GB.
    class CountryRules {
    public:
        CountryRules() = default;
        explicit CountryRules(const QString &text);

        [[nodiscard]] bool active() const { return !kept.isEmpty() || !removed.isEmpty(); }

        [[nodiscard]] const QStringList &keeps() const { return kept; }
        [[nodiscard]] const QStringList &removes() const { return removed; }

        // A server whose country is not known yet is accepted.
        [[nodiscard]] bool accepts(const QString &country) const;

        // The rules as saved: upper case, without repeats, the countries to keep first.
        [[nodiscard]] QString text() const;

        // Items that are no country code; they have no effect.
        [[nodiscard]] const QStringList &unread() const { return wrong; }

        // What to tell about them, or empty.
        [[nodiscard]] QString problem() const;

    private:
        QStringList kept;
        QStringList removed;
        QStringList wrong;
    };

    class ImportFilter {
    public:
        enum class Verdict { Keep, Name, Type, Country };

        explicit ImportFilter(const Configs::SubscriptionOptions &options);

        [[nodiscard]] bool active() const { return keepNames || removeNames || !removeTypes.isEmpty() || rules.active(); }

        [[nodiscard]] const CountryRules &countries() const { return rules; }

        // Saved rules that cannot be used. They are left out rather than read as matching everything.
        [[nodiscard]] const QStringList &warnings() const { return notes; }

        // country: where the server was last found to exit, empty when not known.
        [[nodiscard]] Verdict judge(const Configs::Profile &server, const QString &country) const;

    private:
        std::optional<QRegularExpression> pattern(const QString &text, const QString &field);

        std::optional<QRegularExpression> keepNames;
        std::optional<QRegularExpression> removeNames;
        QSet<QString> removeTypes;
        CountryRules rules;
        QStringList notes;
    };
}
