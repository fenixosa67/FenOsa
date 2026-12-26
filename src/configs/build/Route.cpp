// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Route.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>

#include "include/base/BundledLists.h"
#include "include/base/Json.h"
#include "include/configs/RuleSetMirror.h"
#include "include/configs/build/Dns.h"
#include "include/configs/build/Tags.h"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/database/entities/RawRoute.h"
#include "include/database/entities/RuleSets.h"
#include "include/database/entities/RuleTypes.h"
#include "include/routing/ServerRules.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;
    using Kind = RouteRuleOriginKind;

    namespace {
        // ---- rule sets

        // The copy that came with the program. The core reads it until it has downloaded the set.
        QString bundledCopy(const QString &tag) {
            if (rule_set_list_url(tag).isEmpty()) return {};
            const QFileInfo file(BundledListsFolder() + '/'_L1 + tag + ".srs"_L1);
            return file.isFile() ? file.absoluteFilePath() : QString();
        }

        // A set without rules, for a list one can do without. When a set has never been downloaded and
        // has no copy, the core does not start until the download works; with this one it starts and
        // downloads the real one meanwhile.
        QString emptySet() {
            // The signature, version 1, and "no rules" packed by zlib, without the length Qt puts before it.
            static const QByteArray content = "SRS\x01"_ba + qCompress("\0"_ba, 9).sliced(4);
            const QFileInfo file(u"rule-sets/empty.srs"_s); // in the folder with the program's data
            if (!file.isFile() || file.size() != content.size()) {
                QDir().mkpath(file.path());
                QSaveFile output(file.filePath());
                if (!output.open(QIODevice::WriteOnly) || output.write(content) != content.size() || !output.commit()) return {};
            }
            return file.absoluteFilePath();
        }

        QJsonObject remoteSet(const QString &tag, const QString &address, const QString &copy) {
            const auto format = rule_set_url_format(address);
            QJsonObject set{{"type"_L1, u"remote"_s},
                            {"tag"_L1, tag},
                            {"format"_L1, format.isEmpty() ? u"binary"_s : format},
                            {"url"_L1, address}};
            if (!copy.isEmpty()) set.insert("initial_path"_L1, copy);
            return set;
        }

        QJsonArray ruleSets(const Draft &draft) {
            const auto &ground = draft.routeGround;
            QJsonArray sets;
            bool hasAdblock = false;
            for (const auto &[tag, address]: ground.ruleSets) {
                hasAdblock = hasAdblock || tag == Tag::AdblockSet;
                sets.append(remoteSet(tag, address, bundledCopy(tag)));
            }
            if (ground.adblock && !hasAdblock) {
                const auto empty = emptySet();
                sets.append(remoteSet(Tag::AdblockSet, OnMirror(adblockRuleSetUrl), empty.isEmpty() ? bundledCopy(Tag::AdblockSet) : empty));
            }
            if (draft.tunGround.privateRangesAsSet) {
                const auto ranges = QJsonArray::fromStringList(draft.tunGround.privateRanges);
                sets.append(QJsonObject{{"type"_L1, u"inline"_s},
                                        {"tag"_L1, Tag::PrivateRangesSet},
                                        {"rules"_L1, QJsonArray{QJsonObject{{"ip_cidr"_L1, ranges}}}}});
            }
            return sets;
        }

        // ---- rules

        QJsonObject action(QLatin1String name) { return {{"action"_L1, name}}; }

        // Takes what the outbound says it is responsible for.
        QJsonObject preferredBy(const QString &tag) {
            return {{"preferred_by"_L1, QJsonArray{tag}}, {"action"_L1, u"route"_s}, {"outbound"_L1, tag}};
        }

        // Rules together with where each comes from.
        class RuleList {
        public:
            void add(const QJsonValue &rule, const RouteRuleOrigin &origin) {
                rules_.append(rule);
                origins_.append(origin);
            }
            void add(const QJsonValue &rule, Kind kind, const QString &name = {}) { add(rule, {.kind = kind, .name = name}); }

            [[nodiscard]] bool isAsking(const QString &tag) const {
                return std::ranges::any_of(rules_, [&](const QJsonValue &rule) {
                    return rule.toObject().value("preferred_by"_L1).toArray().contains(tag);
                });
            }

            [[nodiscard]] const QJsonArray &rules() const { return rules_; }
            [[nodiscard]] const QList<RouteRuleOrigin> &origins() const { return origins_; }

        private:
            QJsonArray rules_;
            QList<RouteRuleOrigin> origins_;
        };

        class RouteWriter {
        public:
            RouteWriter(Draft &draft, const RouteProfile &route) : draft_(draft), route_(route) {}

            QString write() {
                if (route_.isRaw) {
                    const auto written = QString2QJsonObject(route_.rawRoute);
                    if (written.isEmpty()) return QObject::tr("The set of routing rules is not valid JSON.");
                    raw_ = RawOutboundsToTags(written, draft_.routeGround.tagOf);
                    if (route_.preventModifications) {
                        writeVerbatim();
                        return {};
                    }
                }
                final_ = finalTag();
                addOwnRules();
                addRulesOfRoute();
                addLastRules();

                auto sets = ruleSets(draft_);
                AppendAll(sets, raw_.value("rule_set"_L1).toArray());
                auto route = raw_;
                route.insert("rules"_L1, list_.rules());
                route.insert("rule_set"_L1, sets);
                const auto insertIfAbsent = [&route](QLatin1String key, const QJsonValue &value) {
                    if (!route.contains(key)) route.insert(key, value);
                };
                insertIfAbsent("final"_L1, final_);
                insertIfAbsent("default_domain_resolver"_L1, DirectResolver());
                if (Settings().enable_stats) insertIfAbsent("find_process"_L1, true);
                if (draft_.isTun) insertIfAbsent("auto_detect_interface"_L1, true);
                finish(route);
                return {};
            }

        private:
            void finish(const QJsonObject &route) {
                draft_.result->coreConfig.insert("route"_L1, route);
                if (isTraceable_) draft_.result->routeRuleOrigins = list_.origins();
            }

            void addWrittenRules() {
                const auto rules = raw_.value("rules"_L1).toArray();
                for (int i = 0; i < rules.size(); ++i) list_.add(rules.at(i), {.kind = Kind::RawRule, .profileRule = i});
            }

            void addGates(bool isSkippingAsked) {
                for (const auto &tag: std::as_const(draft_.vpnAuxiliaries)) {
                    if (!isSkippingAsked || !list_.isAsking(tag)) list_.add(preferredBy(tag), Kind::EndpointGate, tag);
                }
            }

            // Only the tunnels are added: their tags are made up here, so the user cannot write them.
            void writeVerbatim() {
                addWrittenRules();
                addGates(false);
                auto route = raw_;
                if (!draft_.vpnAuxiliaries.isEmpty()) route.insert("rules"_L1, list_.rules());
                finish(route);
            }

            // Where everything goes that no rule is about. Blocking is done by a last rule instead.
            [[nodiscard]] QString finalTag() const {
                if (route_.isRaw) return raw_.contains("final"_L1) ? raw_.value("final"_L1).toString() : Tag::Proxy;
                if (route_.useAllWhenEmpty()) return Tag::Proxy;
                switch (route_.defaultOutboundID) {
                    case blockID: return Tag::Direct;
                    case warpBypassID: return draft_.routeGround.tagOf.at(warpBypassID);
                    default: return outboundIDToString(route_.defaultOutboundID);
                }
            }

            void addOwnRules() {
                for (const auto &rule: draft_.bridges.singRules(BridgeNames::ByTarget)) list_.add(rule, Kind::XrayBridge);
                // The helper program itself must not come back into the tunnel it makes.
                if (const auto &program = draft_.result->extraCoreData->path; !program.isEmpty()) {
                    list_.add(QJsonObject{{"process_path"_L1, QJsonArray{QDir::toNativeSeparators(program)}}, {"action"_L1, u"route"_s}, {"outbound"_L1, Tag::Direct}},
                              Kind::ExtraCore);
                }
                if (draft_.isServingSystemDns()) {
                    list_.add(QJsonObject{{"inbound"_L1, Tag::DnsSystem}, {"action"_L1, u"hijack-dns"_s}}, Kind::SystemDns);
                }
                if (!route_.isRaw) {
                    const bool isSniffing = Settings().traffic_sniffing;
                    if (isSniffing) list_.add(action("sniff"_L1), Kind::Sniff);
                    if (const auto &strategy = Settings().resolve_domain_strategy; !strategy.isEmpty()) {
                        list_.add(QJsonObject{{"inbound"_L1, QJsonArray{Tag::MixedIn, Tag::TunIn}}, {"action"_L1, u"resolve"_s}, {"strategy"_L1, strategy}},
                                  Kind::Resolve);
                    }
                    // Without a look inside, a question for DNS is known by its port alone.
                    list_.add(isSniffing ? QJsonObject{{"protocol"_L1, u"dns"_s}, {"action"_L1, u"hijack-dns"_s}}
                                         : QJsonObject{{"port"_L1, 53}, {"action"_L1, u"hijack-dns"_s}}, Kind::DnsHijack);
                }
                list_.add(QJsonObject{{"inbound"_L1, Tag::DnsIn}, {"action"_L1, u"reject"_s}}, Kind::DnsInboundReject);
            }

            void addRulesOfRoute() {
                const auto start = list_.rules().size();
                if (route_.isRaw) {
                    addWrittenRules();
                } else {
                    QList<int> places;
                    const auto rules = route_.get_route_rules(false, draft_.routeGround.tagOf, &places);
                    isTraceable_ = places.size() == rules.size();
                    for (qsizetype i = 0; i < rules.size(); ++i) {
                        const int place = isTraceable_ ? places.at(i) : -1;
                        if (place < 0) {
                            list_.add(rules.at(i), Kind::AdBlock);
                        } else {
                            list_.add(rules.at(i), {.kind = Kind::ProfileRule, .profileRule = place, .name = route_.Rules.at(place)->name});
                        }
                    }
                }
                if (draft_.hasLayerThreeBridge) putBridgeBeforeDirect(start);
            }

            // Direct traffic that is neither TCP nor UDP takes the bridge. The rule about the bridge never
            // matches the rest, which goes on to the rule itself. It has to stay below "sniff": above it,
            // UDP would be judged before its site is known.
            void putBridgeBeforeDirect(qsizetype start) {
                RuleList list;
                for (qsizetype i = 0; i < list_.rules().size(); ++i) {
                    const auto value = list_.rules().at(i);
                    const auto &origin = list_.origins().at(i);
                    auto rule = value.toObject();
                    const auto what = rule.value("action"_L1).toString();
                    const bool isDirect = rule.value("outbound"_L1).toString() == Tag::Direct && (what.isEmpty() || what == "route"_L1);
                    if (i >= start && isDirect && !rule.contains("preferred_by"_L1)) {
                        rule.insert("preferred_by"_L1, QJsonArray{Tag::LayerThreeDirect});
                        rule.insert("action"_L1, u"route"_s);
                        rule.insert("outbound"_L1, Tag::LayerThreeDirect);
                        list.add(rule, {.kind = Kind::L3Bridge, .profileRule = origin.profileRule, .name = origin.name});
                    }
                    list.add(value, origin);
                }
                list_ = list;
            }

            void addLastRules() {
                addGates(!route_.isRaw); // a rule of the routing set may already ask the tunnel, at a place of its own
                const bool isBlocking = !route_.isRaw && route_.defaultOutboundID == blockID;
                if (draft_.hasLayerThreeBridge && final_ == Tag::Direct && !isBlocking) {
                    list_.add(preferredBy(Tag::LayerThreeDirect), Kind::L3Bridge);
                }
                if (draft_.needs.vpnGates.contains(final_)) {
                    // Traffic the tunnel has no route for is refused. A site has to be looked up first,
                    // or there is no address to compare with the routes.
                    auto resolve = action("resolve"_L1);
                    if (const auto &strategy = Settings().resolve_domain_strategy; !strategy.isEmpty()) resolve.insert("strategy"_L1, strategy);
                    list_.add(resolve, Kind::TunnelGate, final_);
                    list_.add(preferredBy(final_), Kind::TunnelGate, final_);
                    list_.add(action("reject"_L1), Kind::TunnelGate, final_);
                }
                if (isBlocking) list_.add(action("reject"_L1), Kind::BlockFinal);
            }

            Draft &draft_;
            const RouteProfile &route_;
            QJsonObject raw_;
            QString final_;
            RuleList list_;
            bool isTraceable_ = true;
        };
    } // namespace

    QString WriteRoute(Draft &draft) {
        const auto route = Routing::ForServer(dataManager->routesRepo->GetRouteProfile(draft.routeId), draft.server->id);
        if (route == nullptr) return QObject::tr("The chosen set of routing rules no longer exists. Choose another one in the settings.");
        return RouteWriter(draft, *route).write();
    }
} // namespace Configs::Building
