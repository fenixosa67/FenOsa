// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/RoutesRepo.h"

#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/EntityIds.h"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/RuleAttributes.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMutexLocker>

#include <type_traits>
#include <vector>

namespace Configs {
    namespace {
        // --- The columns. A function goes through the fields in the order in which the list beside it names their columns, and both
        // reading and writing use it.

        const std::vector<std::string> RouteColumns = {"name", "default_outbound_id", "is_raw", "raw_route", "prevent_modifications",
                                                       "is_remote", "remote_url", "auto_update", "remote_last_update",
                                                       "endpoint_profile_ids", "inner_hop_endpoint_ids", "dns_json", "custom_dns",
                                                       "source_gid", "list_fallback"};

        template<typename Route, typename Visit>
        void eachRouteField(Route &route, Visit &&visit) {
            visit(route.name);
            visit(route.defaultOutboundID);
            visit(route.isRaw);
            visit(route.rawRoute);
            visit(route.preventModifications);
            visit(route.isRemote);
            visit(route.remoteURL);
            visit(route.autoUpdate);
            visit(route.remoteLastUpdate);
            visit(route.endpointProfileIDs);
            visit(route.innerHopEndpointIDs);
            visit(route.dns);
            visit(route.customDns);
            visit(route.source_gid);
            visit(route.listFallback);
        }

        // Most of a rule are attributes, which know their columns themselves.
        const std::vector<std::string> &ruleColumns() {
            static const auto columns = [] {
                std::vector<std::string> names = {"name", "type", "outbound_id", "action", "sniffers_json", "disabled"};
                for (const auto &attribute : RouteRule::attribute_table())
                    if (attribute.column != nullptr) names.emplace_back(attribute.column);
                return names;
            }();
            return columns;
        }

        template<typename Rule, typename Visit>
        void eachRuleField(Rule &rule, Visit &&visit) {
            visit(rule.name);
            visit(rule.type);
            visit(rule.outboundID);
            visit(rule.action);
            visit(rule.sniffers);
            visit(rule.disabled);
            for (const auto &attribute : RouteRule::attribute_table()) {
                if (attribute.column == nullptr) continue;
                if (auto *flag = attribute.template field<bool>(rule)) visit(*flag);
                else if (auto *text = attribute.template field<QString>(rule)) visit(*text);
                else if (auto *list = attribute.template field<QStringList>(rule)) visit(*list);
            }
        }

        std::string joined(const std::vector<std::string> &names) {
            std::string text;
            for (const auto &name : names) text += (text.empty() ? "" : ", ") + name;
            return text;
        }

        template<typename Json>
        std::string compactJson(const Json &json) {
            return QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString();
        }

        // Puts the fields into the places of a statement.
        class FieldWriter {
        public:
            FieldWriter(SQLite::Statement &statement, int before) : statement(statement), place(before) {}

            void operator()(const QString &value) { put(value.toStdString()); }
            void operator()(const QStringList &value) { put(compactJson(QListStr2QJsonArray(value))); }
            void operator()(const QList<int> &value) { put(compactJson(QListInt2QJsonArray(value))); }
            void operator()(const std::optional<RouteDns> &value) { put(value ? compactJson(value->ToJson()) : std::string()); }
            template<typename Number> requires std::is_integral_v<Number>
            void operator()(const Number &value) { put(static_cast<std::int64_t>(value)); }

        private:
            SQLite::Statement &statement;
            int place;

            template<typename Value>
            void put(const Value &value) { statement.bind(++place, value); }
        };

        // Takes the fields out of the columns of a row.
        class FieldReader {
        public:
            FieldReader(SQLite::Statement &row, int first) : row(row), column(first) {}

            void operator()(QString &value) { value = TextOf(row, column++); }
            void operator()(QStringList &value) { value = QJsonArray2QListString(json().array()); }
            void operator()(QList<int> &value) { value = QJsonArray2QListInt(json().array()); }
            void operator()(std::optional<RouteDns> &value) {
                if (const auto dns = json(); dns.isObject()) value = RouteDns::FromJson(dns.object());
            }
            template<typename Number> requires std::is_integral_v<Number>
            void operator()(Number &value) { value = static_cast<Number>(row.getColumn(column++).getInt64()); }

        private:
            SQLite::Statement &row;
            int column;

            QJsonDocument json() { return QJsonDocument::fromJson(row.getColumn(column++).getText()); }
        };

        // --- Which rules came from the source of the profile, by their place: the next update replaces these. When different servers
        // of a subscription bring different rules, each has the servers it is for.

        using Origins = QMap<int, QList<int>>;

        QJsonArray originsOf(const RouteProfile &route) {
            QJsonArray origins;
            for (int i = 0; i < route.Rules.size(); ++i) {
                const auto &rule = *route.Rules[i];
                if (!rule.remote) continue;
                if (rule.providerIds.isEmpty()) origins << i;
                else origins << QJsonObject{{"index", i}, {"profiles", QListInt2QJsonArray(rule.providerIds)}};
            }
            return origins;
        }

        // None: the row is from a version that did not keep this.
        std::optional<Origins> originsIn(const SQLite::Column &column) {
            if (column.isNull()) return std::nullopt;
            Origins origins;
            for (const auto &entry : QJsonDocument::fromJson(column.getText()).array()) {
                if (entry.isDouble()) origins.insert(entry.toInt(), {});
                const auto servers = QJsonArray2QListInt(entry[u"profiles"].toArray());
                if (!servers.isEmpty()) origins.insert(entry[u"index"].toInt(-1), servers);
            }
            return origins;
        }

        void setOrigins(RouteProfile &route, const std::optional<Origins> &origins) {
            // An update used to replace every rule.
            const bool allRemote = !origins && (route.isRemote || route.source_gid >= 0);
            for (int i = 0; i < route.Rules.size(); ++i) {
                auto &rule = *route.Rules[i];
                rule.remote = origins ? origins->contains(i) : allRemote && rule.type != endpointPreferredBy;
                if (origins) rule.providerIds = origins->value(i);
            }
        }
    }

    RoutesRepo::RoutesRepo(Database &database) : db(database) {
        openTables();
    }

    void RoutesRepo::openTables() const {
        constexpr auto zero = "INTEGER NOT NULL DEFAULT 0";
        constexpr auto none = "INTEGER NOT NULL DEFAULT -1";
        constexpr auto text = "TEXT NOT NULL DEFAULT ''";
        constexpr auto array = "TEXT NOT NULL DEFAULT '[]'";
        constexpr auto time = "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))";
        db.ensureTable("route_profiles", {{"id", "INTEGER PRIMARY KEY"},
                                          {"display_order", zero}, // equal ones are in the order of their numbers
                                          {"name", text},
                                          {"default_outbound_id", none},
                                          {"is_raw", zero},
                                          {"raw_route", text},
                                          {"prevent_modifications", zero},
                                          {"is_remote", zero},
                                          {"remote_url", text},
                                          {"auto_update", zero},
                                          {"remote_last_update", zero},
                                          {"endpoint_profile_ids", array},
                                          {"inner_hop_endpoint_ids", array},
                                          {"dns_json", text},
                                          {"custom_dns", zero},
                                          {"source_gid", none},
                                          {"list_fallback", zero},
                                          {"remote_rules", "TEXT"},
                                          {"created_at", time},
                                          {"updated_at", time}});
        db.ensureTable("route_rules", {{"route_profile_id", "INTEGER NOT NULL"},
                                       {"rule_order", "INTEGER NOT NULL"},
                                       {"name", text},
                                       {"type", zero},
                                       {"disabled", zero},
                                       // What it does
                                       {"action", "TEXT NOT NULL DEFAULT 'route'"},
                                       {"outbound_id", "INTEGER NOT NULL DEFAULT -2"},
                                       {"override_address", "TEXT"},
                                       {"override_port", "TEXT"},
                                       {"tls_fragment", zero},
                                       {"tls_fragment_fallback_delay", "TEXT"},
                                       {"tls_record_fragment", zero},
                                       {"tls_spoof", "TEXT"},
                                       {"tls_spoof_method", "TEXT"},
                                       {"reject_method", "TEXT"},
                                       {"no_drop", zero},
                                       {"sniffers_json", "TEXT"},
                                       {"sniff_override_dest", zero},
                                       {"strategy", "TEXT"},
                                       // What it is for
                                       {"invert", zero},
                                       {"ip_version", "TEXT"},
                                       {"network", "TEXT"},
                                       {"protocol", "TEXT"},
                                       {"inbound_json", "TEXT"},
                                       {"rule_set_json", "TEXT"},
                                       {"domain_json", "TEXT"},
                                       {"domain_suffix_json", "TEXT"},
                                       {"domain_keyword_json", "TEXT"},
                                       {"domain_regex_json", "TEXT"},
                                       {"ip_cidr_json", "TEXT"},
                                       {"ip_is_private", zero},
                                       {"port_json", "TEXT"},
                                       {"port_range_json", "TEXT"},
                                       {"source_ip_cidr_json", "TEXT"},
                                       {"source_ip_is_private", zero},
                                       {"source_port_json", "TEXT"},
                                       {"source_port_range_json", "TEXT"},
                                       {"process_name_json", "TEXT"},
                                       {"process_path_json", "TEXT"},
                                       {"process_path_regex_json", "TEXT"},
                                       {"package_name_json", "TEXT"},
                                       {"wifi_ssid_json", "TEXT"},
                                       {"wifi_bssid_json", "TEXT"}},
                       "PRIMARY KEY (route_profile_id, rule_order), FOREIGN KEY(route_profile_id) REFERENCES route_profiles(id) ON DELETE CASCADE");
    }

    QList<std::shared_ptr<RouteProfile>> RoutesRepo::read(const std::string &condition) const {
        QList<std::shared_ptr<RouteProfile>> routes;
        QHash<int, std::shared_ptr<RouteProfile>> fresh; // those that nobody has open
        QHash<int, std::optional<Origins>> origins;
        try {
            const auto row = db.queryThrow("SELECT id, remote_rules, " + joined(RouteColumns) + " FROM route_profiles " + condition + " ORDER BY display_order, id");
            while (row->executeStep()) {
                const int id = row->getColumn(0).getInt();
                auto route = live.find(id);
                if (route == nullptr) {
                    route = NewRouteProfile();
                    route->id = id;
                    eachRouteField(*route, FieldReader(*row, 2));
                    route->customDns = route->customDns && route->dns.has_value();
                    fresh.insert(id, route);
                    origins.insert(id, originsIn(row->getColumn(1)));
                }
                routes << route;
            }
            if (fresh.isEmpty()) return routes;
            const auto rules = db.queryThrow("SELECT route_profile_id, " + joined(ruleColumns()) + " FROM route_rules WHERE route_profile_id IN (" +
                                             JoinIds(fresh.keys()) + ") ORDER BY route_profile_id, rule_order");
            while (rules->executeStep()) {
                const auto rule = std::make_shared<RouteRule>();
                eachRuleField(*rule, FieldReader(*rules, 1));
                if (rule->type == endpointPreferredBy) rule->disabled = false; // there is no such thing, but older versions could save it
                fresh.value(rules->getColumn(0).getInt())->Rules << rule;
            }
        } catch (const std::exception &e) {
            // Not without its rules: saving it like this would lose them.
            NotifyError("RoutesRepo::read", e);
            return {};
        }
        for (const auto &route : std::as_const(fresh)) {
            setOrigins(*route, origins.value(route->id));
            live.add(route->id, route);
        }
        return routes;
    }

    bool RoutesRepo::write(const RouteProfile &route) const {
        static const std::string insertRoute = [] {
            std::string places, updates;
            for (const auto &column : RouteColumns) {
                places += ", ?";
                updates += ", " + column + " = excluded." + column;
            }
            return "INSERT INTO route_profiles (id, remote_rules, " + joined(RouteColumns) + ", display_order) VALUES (?, ?" + places +
                   ", (SELECT COALESCE(MAX(display_order), -1) + 1 FROM route_profiles))"
                   " ON CONFLICT(id) DO UPDATE SET remote_rules = excluded.remote_rules, updated_at = strftime('%s', 'now')" + updates;
        }();
        static const std::string insertRule = [] {
            std::string places;
            for (std::size_t i = 0; i < ruleColumns().size(); ++i) places += ", ?";
            return "INSERT INTO route_rules (route_profile_id, rule_order, " + joined(ruleColumns()) + ") VALUES (?, ?" + places + ")";
        }();
        return db.transaction("saving a routing profile", [&] {
            const auto toRoutes = db.queryThrow(insertRoute, route.id, compactJson(originsOf(route)));
            eachRouteField(route, FieldWriter(*toRoutes, 2));
            toRoutes->exec();
            db.execThrow("DELETE FROM route_rules WHERE route_profile_id = ?", route.id);
            const auto toRules = db.queryThrow(insertRule, route.id);
            int place = 0;
            for (const auto &rule : route.Rules) {
                toRules->reset(); // the number of the profile stays
                toRules->bind(2, place++);
                eachRuleField(std::as_const(*rule), FieldWriter(*toRules, 2));
                toRules->exec();
            }
            db.countWrites(1 + place);
            return true;
        });
    }

    std::shared_ptr<RouteProfile> RoutesRepo::NewRouteProfile() {
        return std::make_shared<RouteProfile>();
    }

    bool RoutesRepo::AddRouteProfile(const std::shared_ptr<RouteProfile> &route) {
        const QMutexLocker locker(&mutex);
        if (route->id >= 0) return false;
        const auto id = TakeIds(db, "route_profile_last_id");
        if (!id) return false;
        route->id = *id;
        if (!write(*route)) {
            route->id = -1;
            return false;
        }
        live.add(*id, route);
        ++revision;
        return true;
    }

    bool RoutesRepo::Save(const std::shared_ptr<RouteProfile> &route) {
        if (route == nullptr || route->id < 0) return false;
        const QMutexLocker locker(&mutex);
        const bool saved = write(*route);
        live.add(route->id, route);
        ++revision;
        return saved;
    }

    void RoutesRepo::DeleteRouteProfiles(const QList<int> &ids) {
        if (ids.isEmpty()) return;
        QSet<int> sources;
        {
            const QMutexLocker locker(&mutex);
            const bool done = db.transaction("RoutesRepo::DeleteRouteProfiles", [&] {
                db.readByIds("SELECT source_gid FROM route_profiles WHERE source_gid >= 0 AND id IN", ids,
                             [&](SQLite::Statement &row) { sources.insert(row.getColumn(0).getInt()); });
                db.deleteByIds("route_profiles", "id", ids);
                return true;
            });
            if (!done) return;
            for (const int id : ids) live.remove(id);
            ++revision;
        }
        letGoOf(QSet<int>(ids.begin(), ids.end()), sources); // without the lock, as the groups have their own
    }

    void RoutesRepo::letGoOf(const QSet<int> &deleted, const QSet<int> &sources) {
        auto &groups = *dataManager->groupsRepo;
        for (const int gid : groups.GetAllGroupIds()) {
            const auto group = groups.GetGroup(gid);
            if (group == nullptr) continue;
            const bool used = deleted.contains(group->route_id);
            const bool imports = group->import_sub_route && sources.contains(gid);
            if (used) {
                group->route_id = -1;
                LogForUser(QStringLiteral("[Groups] %1: routing profile reset to Default (its profile was deleted)").arg(group->name));
            }
            if (imports) {
                group->import_sub_route = false;
                LogForUser(QStringLiteral("[Groups] %1: stopped importing the subscription's routing profile (it was deleted)").arg(group->name));
            }
            if (used || imports) groups.Save(group);
        }

        auto &settings = *dataManager->settingsRepo;
        if (!deleted.contains(settings.current_route_id)) return;
        auto left = GetAllRouteProfileIds();
        if (left.isEmpty()) {
            const auto usual = RouteProfile::GetDefaultChain();
            AddRouteProfile(usual);
            left << usual->id;
        }
        settings.current_route_id = left.first();
        settings.Save();
    }

    std::shared_ptr<RouteProfile> RoutesRepo::GetRouteProfile(int id) const {
        const QMutexLocker locker(&mutex);
        if (auto route = live.find(id)) return route;
        return read("WHERE id = " + std::to_string(id)).value(0);
    }

    QList<int> RoutesRepo::GetAllRouteProfileIds() const {
        QList<int> ids;
        if (const auto row = db.query("SELECT id FROM route_profiles ORDER BY display_order, id"))
            while (row->executeStep()) ids << row->getColumn(0).getInt();
        return ids;
    }

    QList<std::shared_ptr<RouteProfile>> RoutesRepo::GetAllRouteProfiles() const {
        const QMutexLocker locker(&mutex);
        return read();
    }

    bool RoutesRepo::SetRouteProfilesOrder(const QList<int> &ids) {
        const QMutexLocker locker(&mutex);
        const auto before = GetAllRouteProfileIds();
        QList<int> order;
        for (const int id : ids + before)
            if (before.contains(id) && !order.contains(id)) order << id;
        if (order == before) return false;
        const bool saved = db.transaction("RoutesRepo::SetRouteProfilesOrder", [&] {
            for (int place = 0; place < order.size(); ++place)
                db.execThrow("UPDATE route_profiles SET display_order = ? WHERE id = ?", place, order[place]);
            return true;
        });
        if (saved) ++revision;
        return saved;
    }

    bool RoutesRepo::HasRouteProfile(int id) const {
        if (id < 0) return false;
        const QMutexLocker locker(&mutex);
        if (live.find(id) != nullptr) return true;
        const auto row = db.query("SELECT 1 FROM route_profiles WHERE id = ?", id);
        return row && row->executeStep();
    }

    std::optional<RouteDns> RoutesRepo::GetCustomDns(int id) const {
        const QMutexLocker locker(&mutex);
        if (const auto route = live.find(id)) return route->ActiveDns();
        std::optional<RouteDns> dns;
        const auto row = db.query("SELECT dns_json FROM route_profiles WHERE id = ? AND custom_dns <> 0", id);
        if (row && row->executeStep()) FieldReader(*row, 0)(dns);
        return dns;
    }

    QList<int> RoutesRepo::OwnedBy(int gid) const {
        QList<int> ids;
        if (gid < 0) return ids;
        if (const auto row = db.query("SELECT id FROM route_profiles WHERE source_gid = ? ORDER BY id", gid))
            while (row->executeStep()) ids << row->getColumn(0).getInt();
        return ids;
    }
}
