// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ImportFilter.h"

#include "include/configs/common/Protocols.h"
#include "include/database/entities/Profile.h"
#include "include/database/entities/SubscriptionOptions.h"
#include "include/validation/ValidationText.h"

#include <algorithm>

namespace Subscription {
    namespace {
        const QString listSeparator = QStringLiteral(", ");

        bool isLatinCapital(QChar c) { return c >= QLatin1Char('A') && c <= QLatin1Char('Z'); }

        // The country's code as the exit check reports it, or empty.
        QString codeOfCountry(QStringView text) {
            auto code = text.trimmed().toString().toUpper();
            if (code.size() != 2 || !std::ranges::all_of(code, isLatinCapital)) return {};
            // The name everybody uses for the United Kingdom is not its code.
            return code == QLatin1String("UK") ? QStringLiteral("GB") : code;
        }

        void addOnce(QStringList &list, const QString &item) {
            if (!list.contains(item)) list << item;
        }
    }

    CountryRules::CountryRules(const QString &text) {
        for (const auto part : QStringView(text).split(QLatin1Char(','))) {
            const auto item = part.trimmed();
            if (item.isEmpty()) continue;
            const bool removes = item.startsWith(QLatin1Char('!'));
            const auto code = codeOfCountry(removes ? item.sliced(1) : item);
            if (code.isEmpty()) wrong << item.toString();
            else addOnce(removes ? removed : kept, code);
        }
    }

    bool CountryRules::accepts(const QString &country) const {
        const auto code = country.trimmed().toUpper();
        if (country.isEmpty()) return true;
        return !removed.contains(code) && (kept.isEmpty() || kept.contains(code));
    }

    QString CountryRules::text() const {
        auto items = kept;
        for (const auto &code : removed) items << QLatin1Char('!') + code;
        return items.join(QLatin1Char(','));
    }

    QString CountryRules::problem() const {
        if (wrong.isEmpty()) return {};
        return ValidationText::tr("Not a two-letter country code: %1. Use codes such as HK,JP to keep only those countries, or !RU to remove one.")
            .arg(wrong.join(listSeparator));
    }

    ImportFilter::ImportFilter(const Configs::SubscriptionOptions &options) : rules(options.country_filter) {
        keepNames = pattern(options.name_filter, ValidationText::tr("Keep only matching"));
        removeNames = pattern(options.name_exclude, ValidationText::tr("Remove matching"));

        for (const auto &id : options.type_exclude) {
            const auto types = Configs::Protocols::ExcludedWith(id);
            if (types.isEmpty()) notes << ValidationText::tr("Unknown protocol in Remove types, ignored: %1").arg(id);
            else removeTypes += QSet<QString>(types.begin(), types.end());
        }

        if (!rules.unread().isEmpty()) {
            notes << ValidationText::tr("Not a two-letter country code, ignored: %1").arg(rules.unread().join(listSeparator));
        }
    }

    std::optional<QRegularExpression> ImportFilter::pattern(const QString &text, const QString &field) {
        const auto wanted = text.trimmed();
        if (wanted.isEmpty()) return {};
        QRegularExpression regex(wanted, QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            notes << ValidationText::tr("%1 is not a valid regular expression, so it was ignored: %2").arg(field, regex.errorString());
            return {};
        }
        // Compiled now, as it is about to be tried on every server.
        regex.optimize();
        return regex;
    }

    ImportFilter::Verdict ImportFilter::judge(const Configs::Profile &server, const QString &country) const {
        if (removeTypes.contains(server.type)) return Verdict::Type;
        if (keepNames || removeNames) {
            const auto name = server.outbound ? server.outbound->shownName() : server.name;
            if (removeNames && removeNames->match(name).hasMatch()) return Verdict::Name;
            if (keepNames && !keepNames->match(name).hasMatch()) return Verdict::Name;
        }
        return rules.accepts(country) ? Verdict::Keep : Verdict::Country;
    }
}
