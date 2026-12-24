// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/autoselector.h"

#include <QSet>

#include <algorithm>

#include "include/base/Json.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/Group.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr int maxHistory = 2000;

        // A saved field of a selector, in the order of the document.
        struct SelectorField {
            QLatin1StringView key;
            void (*read)(autoSelector &, const QJsonValue &);
            QJsonValue (*write)(const autoSelector &);
        };

        // Anything else than a number, a text or a truth value gives the value of a new selector.
        template <auto member>
        SelectorField plainField(QLatin1StringView key) {
            using Value = std::decay_t<decltype(std::declval<autoSelector &>().*member)>;
            return {key,
                    [](autoSelector &of, const QJsonValue &value) {
                        static const autoSelector fresh;
                        if constexpr (std::is_same_v<Value, bool>) of.*member = value.toBool(fresh.*member);
                        else if constexpr (std::is_same_v<Value, int>) of.*member = value.toInt(fresh.*member);
                        else if constexpr (std::is_same_v<Value, qint64>) of.*member = static_cast<qint64>(value.toDouble());
                        else if constexpr (std::is_same_v<Value, QList<int>>) of.*member = QJsonArray2QListInt(value.toArray());
                        else of.*member = value.toString(fresh.*member);
                    },
                    [](const autoSelector &of) -> QJsonValue {
                        if constexpr (std::is_same_v<Value, QList<int>>) return QListInt2QJsonArray(of.*member);
                        else if constexpr (std::is_same_v<Value, qint64>) return static_cast<double>(of.*member);
                        else return of.*member;
                    }};
        }

        using Selector = autoSelector;
        const SelectorField selectorFields[] = {
            plainField<&Selector::name>("name"_L1),
            plainField<&Selector::gids>("gids"_L1),
            plainField<&Selector::nameFilter>("name_filter"_L1),
            plainField<&Selector::countryFilter>("country_filter"_L1),
            plainField<&Selector::buildLimit>("build_limit"_L1),
            plainField<&Selector::testURL>("test_url"_L1),
            plainField<&Selector::connectivityURL>("connectivity_url"_L1),
            plainField<&Selector::intervalSec>("interval_sec"_L1),
            plainField<&Selector::toleranceMs>("tolerance_ms"_L1),
            plainField<&Selector::maxRTTms>("max_rtt_ms"_L1),
            plainField<&Selector::expected>("expected"_L1),
            plainField<&Selector::interruptOnSwitch>("interrupt_on_switch"_L1),
            plainField<&Selector::balance>("balance"_L1),
            plainField<&Selector::balanceMode>("balance_mode"_L1),
            plainField<&Selector::strategy>("strategy"_L1),
            {"tiers"_L1,
             [](Selector &of, const QJsonValue &value) {
                 of.tiers.clear();
                 for (const auto &item : value.toArray()) {
                     const auto tier = item.toObject();
                     of.tiers.append({tier.value("gid"_L1).toInt(-1), tier.value("name_filter"_L1).toString()});
                 }
             },
             [](const Selector &of) -> QJsonValue {
                 QJsonArray all;
                 for (const auto &tier : of.tiers) all.append(QJsonObject{{u"gid"_s, tier.gid}, {u"name_filter"_s, tier.nameFilter}});
                 return all;
             }},
            plainField<&Selector::passive>("passive"_L1),
            plainField<&Selector::pool>("pool"_L1),
            plainField<&Selector::poolRankedAt>("pool_ranked_at"_L1),
            plainField<&Selector::pinnedID>("pinned_id"_L1),
            plainField<&Selector::lastBuilt>("last_built"_L1),
            plainField<&Selector::lastBuiltAt>("last_built_at"_L1),
            {"history"_L1, [](Selector &of, const QJsonValue &value) { of.history = value.toArray(); }, [](const Selector &of) -> QJsonValue { return of.history; }},
        };

        QString countryRule(const QString &item) {
            const auto code = item.startsWith(u'!') ? QStringView(item).sliced(1).trimmed() : QStringView(item);
            const auto isLatin = [](QChar letter) { return letter.unicode() < 0x80 && letter.isLetter(); };
            if (code.size() == 2 && std::all_of(code.cbegin(), code.cend(), isLatin)) return {};
            return ValidationText::tr("Use two-letter country codes separated by commas, for example DE,NL,FR; "
                                      "put ! before a code to exclude that country, for example !RU.");
        }
    }

    int autoSelector::ActiveSize() const {
        constexpr int challengers = 5;
        return std::min(expected + challengers, buildLimit);
    }

    int autoSelector::BenchIntervalSec(int built) const {
        // Two seconds for each server, but between ten minutes and half an hour.
        return std::max(intervalSec, std::clamp(built * 2, 10 * 60, 30 * 60));
    }

    int autoSelector::WatchIntervalSec() const {
        return std::min(intervalSec, 15);
    }

    void autoSelector::Normalize() {
        QSet<int> seen;
        gids.removeIf([&seen](int gid) {
            const bool isTwice = seen.contains(gid);
            seen.insert(gid);
            return isTwice || gid < 0;
        });
        buildLimit = std::clamp(buildLimit, 1, kMaxBuildLimit);
        expected = std::clamp(expected, 1, buildLimit);
        intervalSec = std::max(intervalSec, 10);
        toleranceMs = std::max(toleranceMs, kMinToleranceMs);
        maxRTTms = std::max(maxRTTms, 0);
        if (balanceMode != "connection"_L1) balanceMode = u"rotate"_s;
        if (!Prioritized()) strategy = u"latency"_s;
        for (auto &tier : tiers) tier.gid = std::max(tier.gid, -1);
    }

    void autoSelector::RecordHistory(const QList<int> &ids, const QHash<int, QString> &names, qint64 now) {
        QHash<int, QJsonObject> known;
        QList<int> order;
        for (const auto &item : std::as_const(history)) {
            const auto entry = item.toObject();
            const int id = entry.value("id"_L1).toInt(-1);
            if (id < 0) continue;
            order.append(id);
            known.insert(id, entry);
        }
        const auto stamp = static_cast<double>(now);
        for (const int id : ids) {
            const bool isNew = !known.contains(id);
            auto &entry = known[id];
            if (isNew) entry = {{u"id"_s, id}, {u"first"_s, stamp}};
            else order.removeOne(id);
            order.prepend(id);
            entry.insert("last"_L1, stamp);
            entry.insert("builds"_L1, entry.value("builds"_L1).toInt() + 1);
            if (const auto name = names.constFind(id); name != names.cend()) entry.insert("name"_L1, *name);
        }
        if (order.size() > maxHistory) order.resize(maxHistory);
        history = {};
        for (const int id : std::as_const(order)) {
            const auto &entry = known[id];
            history.append(QJsonObject{
                {u"id"_s, id},
                {u"first"_s, entry.value("first"_L1).toDouble()},
                {u"last"_s, entry.value("last"_L1).toDouble()},
                {u"builds"_s, entry.value("builds"_L1).toInt()},
                {u"fails"_s, entry.value("fails"_L1).toInt()},
                {u"name"_s, entry.value("name"_L1).toString()},
            });
        }
    }

    bool autoSelector::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        for (const auto &field : selectorFields) {
            if (const auto value = object.constFind(field.key); value != object.constEnd()) field.read(*this, *value);
        }
        // Profiles from the time when a selector had one group.
        if (const int gid = object.value("gid"_L1).toInt(-1); gid >= 0 && !object.contains("gids"_L1)) gids = {gid};
        Normalize();
        return true;
    }

    QJsonObject autoSelector::saved() const {
        // Older versions of the program look for the one group.
        QJsonObject object{{u"type"_s, u"autoselector"_s}, {u"gid"_s, gids.value(0, -1)}};
        for (const auto &field : selectorFields) object.insert(field.key, field.write(*this));
        return object;
    }

    BuildResult autoSelector::build() const {
        return {{}, u"Cannot call Build on an auto selector config"_s};
    }

    QString autoSelector::typeName() const {
        return QObject::tr("Auto Selector");
    }

    QString autoSelector::shownAddress() const {
        if (gids.isEmpty()) return QObject::tr("no group");
        QStringList names;
        for (const int gid : gids) {
            if (const auto group = dataManager->groupsRepo->GetGroup(gid)) names << group->name;
        }
        return names.isEmpty() ? QObject::tr("missing group") : names.join(", "_L1);
    }

    void autoSelector::check(Validation::Issues &into) const {
        Server::check(into);
        const auto fail = [&into](const QString &field, const QString &problem, const QString &value = {}) {
            if (!problem.isEmpty()) into.append({Validation::Severity::Error, field, problem, value});
        };
        fail(u"name_filter"_s, Validation::Regex(nameFilter), nameFilter);
        fail(u"country_filter"_s, Validation::EachItem(countryFilter, Validation::Split::Comma, countryRule), countryFilter);
        fail(u"test_url"_s, Validation::Url(testURL, {u"http"_s, u"https"_s}), testURL);
        fail(u"connectivity_url"_s, Validation::Url(connectivityURL, {u"http"_s, u"https"_s}), connectivityURL);
        if (!Prioritized()) return;
        if (tiers.isEmpty()) fail(u"tiers"_s, ValidationText::tr("Add at least one tier to choose in priority order."));
        for (qsizetype i = 0; i < tiers.size(); ++i) {
            const auto &tier = tiers.at(i);
            const auto field = u"tiers[%1]"_s.arg(i);
            // It would take every server and leave the tiers below it without any.
            if (tier.gid < 0 && tier.nameFilter.trimmed().isEmpty()) fail(field, ValidationText::tr("Pick a group or enter a name pattern for this tier."));
            fail(field + ".name_filter"_L1, Validation::Regex(tier.nameFilter), tier.nameFilter);
        }
    }
} // namespace Configs
