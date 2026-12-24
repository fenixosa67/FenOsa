// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Dns.h"

#include <QCryptographicHash>
#include <QDir>
#include <QSet>

#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/DnsAddress.h"
#include "include/configs/build/DnsRules.h"
#include "include/configs/build/Tags.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/DatabaseManager.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        // An address nobody can read still becomes a server, so a configuration saved long ago is
        // refused by the core and not by us.
        QJsonObject serverFromUnreadable(const QString &address) {
            constexpr auto dhcp = "dhcp://"_L1;
            if (address.startsWith(dhcp)) {
                const auto name = address.mid(dhcp.size());
                return {{"type"_L1, u"dhcp"_s}, {"interface"_L1, name == "auto"_L1 ? QString() : name}};
            }

            auto type = u"udp"_s;
            auto host = address;
            for (const auto &scheme: {u"udp"_s, u"tcp"_s, u"tls"_s, u"quic"_s, u"https"_s, u"h3"_s}) {
                if (!address.startsWith(scheme + "://"_L1)) continue;
                type = scheme;
                host = address.mid(scheme.size() + 3);
                break;
            }
            QString path;
            if (type == "https"_L1 || type == "h3"_L1) {
                if (const auto slash = host.indexOf(u'/'); slash >= 0) {
                    path = host.mid(slash);
                    host.truncate(slash);
                }
            }
            const auto pieces = host.split(u':');
            QJsonObject server{{"type"_L1, type}, {"server"_L1, pieces.first()}};
            if (pieces.size() > 1) server.insert("server_port"_L1, pieces.at(1).toInt());
            if (!path.isEmpty()) server.insert("path"_L1, path);
            return server;
        }

        // The system's own resolver.
        QJsonObject systemServer(const Draft &draft) {
            // systemd-resolved sends what it is asked back into Tun, and the kill switch drops what it
            // sends past Tun. On a Mac the system resolver under Tun is our own listener.
            const bool isLoop = draft.isSystemdResolved ? draft.dnsAvoidsTun() || Settings().kill_switch
                                                        : draft.os == Darwin && draft.dnsAvoidsTun();
            return {{"type"_L1, isLoop ? u"underlying"_s : u"local"_s}};
        }

        QJsonObject serverAt(const Draft &draft, const QString &address) {
            DnsAddress at;
            QString why;
            if (!ParseDnsAddress(address, &at, &why)) {
                // Tests build a configuration for each batch and would say it over and over.
                if (draft.isRun()) LogForUser(QObject::tr("DNS address \"%1\" is invalid: %2").arg(address, why));
                return serverFromUnreadable(address);
            }
            if (at.type == "local"_L1) return systemServer(draft);
            if (at.type == "dhcp"_L1) return {{"type"_L1, at.type}, {"interface"_L1, at.iface}};

            QJsonObject server{{"type"_L1, at.type}, {"server"_L1, at.server}};
            if (at.port > 0) server.insert("server_port"_L1, at.port);
            if (!at.path.isEmpty()) server.insert("path"_L1, at.path);
            return server;
        }

        // Xray carries UDP badly. Public resolvers answer over HTTPS at the same address; for others
        // Google's steps in.
        void preferHttps(QJsonObject &server) {
            static const QSet<QString> withHttps = {
                u"8.8.8.8"_s, u"8.8.4.4"_s,                                             // Google
                u"1.1.1.1"_s, u"1.0.0.1"_s, u"1.1.1.2"_s, u"1.0.0.2"_s, u"1.1.1.3"_s, u"1.0.0.3"_s, // Cloudflare
                u"9.9.9.9"_s, u"149.112.112.112"_s,                                     // Quad9
                u"94.140.14.14"_s, u"94.140.15.15"_s,                                   // AdGuard
            };
            const auto type = server.value("type"_L1).toString();
            if (type != "udp"_L1 && type != "quic"_L1) return;
            const auto address = server.value("server"_L1).toString();
            server = {{"type"_L1, u"https"_s},
                      {"server"_L1, withHttps.contains(address) ? address : u"8.8.8.8"_s},
                      {"path"_L1, u"/dns-query"_s}};
        }

        // An empty setting stays an address, so that it is reported like any other bad one.
        QStringList addressesIn(const QString &setting) {
            const auto addresses = SplitDnsAddresses(setting);
            return addresses.isEmpty() ? QStringList{setting} : addresses;
        }

        QJsonObject echServer(const Draft &draft, const QString &tag, const QString &address) {
            auto server = serverAt(draft, address);
            server.insert("tag"_L1, tag);
            server.insert("domain_resolver"_L1, Tag::DnsLocal);
            return server;
        }

        // Puts the section together. The order of the steps is the order of servers and rules.
        class DnsWriter {
        public:
            using Place = DnsRules::Place;

            DnsWriter(const Draft &draft, const HopNeeds &needs, const QStringList &vpnAuxiliaries)
                : draft_(draft), needs_(needs), vpnAuxiliaries_(vpnAuxiliaries),
                  directAddresses_(addressesIn(draft.dns.direct_dns)), remoteAddresses_(addressesIn(draft.dns.remote_dns)),
                  direct_(Tag::DnsDirect, directAddresses_.size(), draft.dns.direct_dns_disable_ipv6),
                  remote_(Tag::DnsRemote, remoteAddresses_.size(), draft.dns.remote_dns_disable_ipv6) {}

            QJsonObject write() {
                // A test only looks up the names of servers, and does it directly.
                const bool isRun = draft_.isRun();
                if (isRun) {
                    addRemote();
                    if (draft_.server->type == "tailscale"_L1) addTailscale();
                }
                addDirect();
                if (isRun) {
                    if (Settings().dns_predefined_enable) addFixedAddresses();
                    if (Settings().dns_use_hosts) addHostsFile();
                    if (!needs_.dnsTunnelDomains.isEmpty()) {
                        rules_.send(Place::First, {{"domain_suffix"_L1, QJsonArray::fromStringList(needs_.dnsTunnelDomains)}},
                                    direct_.withIPv6());
                    }
                    if (draft_.routeGround.adblock) hideKeysOfAds();
                    addVpnServers();
                    addExtraCore();
                }
                if (draft_.dns.fake_dns) addFakeAddresses();
                addRoutingRules();

                const auto &local = Settings().core_box_underlying_dns;
                add(serverAt(draft_, local.isEmpty() ? u"local"_s : local), Tag::DnsLocal);
                // Only hops name these, the core asks for ECH keys past the rules.
                for (const auto &[tag, address]: needs_.echResolvers.asKeyValueRange()) {
                    servers_.append(echServer(draft_, tag, address));
                }
                return section();
            }

        private:
            void add(QJsonObject server, const QString &tag) {
                server.insert("tag"_L1, tag);
                servers_.append(server);
            }

            void addRemote() {
                for (qsizetype i = 0; i < remoteAddresses_.size(); ++i) {
                    auto server = serverAt(draft_, remoteAddresses_.at(i));
                    if (draft_.isProxyOnXray) preferHttps(server);
                    server.insert("domain_resolver"_L1, Tag::DnsLocal);
                    server.insert("detour"_L1, Tag::Proxy);
                    add(server, remote_.servers.at(i));
                }
            }

            void addDirect() {
                for (qsizetype i = 0; i < directAddresses_.size(); ++i) {
                    auto server = serverAt(draft_, directAddresses_.at(i));
                    server.insert("domain_resolver"_L1, Tag::DnsLocal);
                    add(server, direct_.servers.at(i));
                }
            }

            void addTailscale() {
                // Signing in to Tailscale happens before there is a tunnel.
                rules_.send(Place::Then,
                            {{"domain"_L1, QJsonArray{u"controlplane.tailscale.com"_s, u"login.tailscale.com"_s,
                                                      u"log.tailscale.io"_s}},
                             {"domain_suffix"_L1, QJsonArray{u"tailscale.com"_s, u"tailscale.net"_s, u"tailscale.io"_s}}},
                            direct_.withIPv6());
                const auto *tailscale = draft_.server->Tailscale();
                if (tailscale == nullptr) return;
                add({{"type"_L1, u"tailscale"_s},
                     {"endpoint"_L1, Tag::Proxy},
                     {"accept_default_resolvers"_L1, tailscale->globalDNS}},
                    Tag::DnsTailscale);
                rules_.add(Place::Then, {{"domain_suffix"_L1, QJsonArray{u"ts.net"_s, u"tailscale.net"_s}},
                                         {"action"_L1, u"route"_s},
                                         {"server"_L1, Tag::DnsTailscale}});
            }

            void addFixedAddresses() {
                QList<PredefinedDNSEntry> sites;
                if (!ParsePredefinedDNS(Settings().dns_predefined_rules, sites)) return;
                const auto answer = [this](const QString &domain, const QString &type, const QStringList &addresses) {
                    QJsonObject rule{{"domain"_L1, domain}, {"action"_L1, u"predefined"_s}, {"query_type"_L1, type}};
                    if (addresses.isEmpty()) {
                        // The other family must not get past the fixed address.
                        rule.insert("rcode"_L1, u"NXDOMAIN"_s);
                    } else {
                        QJsonArray answers;
                        // The core puts the name that was asked in place of "*.".
                        for (const auto &address: addresses) answers.append(u"*. IN %1 %2"_s.arg(type, address));
                        rule.insert("rcode"_L1, u"NOERROR"_s);
                        rule.insert("answer"_L1, answers);
                    }
                    rules_.add(Place::First, rule);
                };
                for (const auto &site: std::as_const(sites)) {
                    answer(site.domain, u"A"_s, site.v4);
                    answer(site.domain, u"AAAA"_s, site.v6);
                }
            }

            void addHostsFile() {
                add({{"type"_L1, u"hosts"_s}}, Tag::DnsHosts);
                // The hosts file says "no such site" to all it does not know, so it is asked only about
                // what it lists.
                rules_.add(Place::First, {{"preferred_by"_L1, QJsonArray{Tag::DnsHosts}},
                                          {"query_type"_L1, QJsonArray{u"A"_s, u"AAAA"_s}},
                                          {"action"_L1, u"route"_s},
                                          {"server"_L1, Tag::DnsHosts},
                                          {"disable_cache"_L1, true}});
            }

            void hideKeysOfAds() {
                // An HTTPS record carries ECH keys, and with them a connection hides the name it would
                // be blocked by. Stands before the tunnels: their servers would hand the keys out.
                rules_.add(Place::First, {{"rule_set"_L1, QJsonArray{Tag::AdblockSet}},
                                          {"query_type"_L1, QJsonArray{u"HTTPS"_s}},
                                          {"action"_L1, u"predefined"_s},
                                          {"rcode"_L1, u"NOERROR"_s}});
            }

            void addVpnServers() {
                // Tunnels that rules name come in the order of the rules, the others after them.
                QStringList order;
                for (const auto &tag: vpnAuxiliaries_) {
                    if (needs_.vpnEndpoints.contains(tag)) order.append(tag);
                }
                for (const auto &tag: needs_.vpnEndpoints.keys()) {
                    if (!order.contains(tag)) order.append(tag);
                }
                for (const auto &endpoint: std::as_const(order)) {
                    const auto tag = Tag::DnsVpnPrefix + u'-' + endpoint;
                    QJsonObject server{{"type"_L1, needs_.vpnEndpoints.value(endpoint)}, {"endpoint"_L1, endpoint}};
                    if (endpoint == needs_.strictVpn) {
                        server.insert("accept_default_resolvers"_L1, true);
                        server.insert("accept_search_domain"_L1, true);
                        remote_ = DnsRole(tag, 1, remote_.isWithoutIPv6);
                    }
                    add(server, tag);
                    rules_.add(Place::First,
                               {{"preferred_by"_L1, QJsonArray{tag}}, {"action"_L1, u"route"_s}, {"server"_L1, tag}});
                }
            }

            void addExtraCore() {
                const auto &path = draft_.result->extraCoreData->path;
                if (path.isEmpty()) return;
                rules_.send(Place::Then, {{"process_path"_L1, QJsonArray{QDir::toNativeSeparators(path)}}}, direct_);
            }

            void addFakeAddresses() {
                QJsonObject server{{"type"_L1, u"fakeip"_s}, {"inet4_range"_L1, u"198.18.0.0/15"_s}};
                // Without a range the server itself says that there is no IPv6 address. The range is not
                // a private one: Tun leaves those alone.
                if (!draft_.dns.fakeip_disable_ipv6) server.insert("inet6_range"_L1, u"2001:db8::/32"_s);
                add(server, Tag::DnsFake);
                rules_.add(Place::Then, {{"query_type"_L1, QJsonArray{u"A"_s, u"AAAA"_s}},
                                         {"action"_L1, u"route"_s},
                                         {"server"_L1, Tag::DnsFake}});
            }

            void addRoutingRules() {
                const auto &ground = draft_.dnsGround;
                // Rules bound to a network come first, as they do among the routing rules.
                for (const auto &entry: ground.conditional) {
                    const bool isDirect = entry.server == Tag::DnsDirect;
                    if (!isDirect && !draft_.isRun()) continue;
                    rules_.sendSites(Place::Then, entry.selectors, isDirect ? direct_ : remote_, entry.conditions);
                }
                if (ground.hasDirectSites) rules_.sendSites(Place::Then, ground.direct, direct_);

                const bool isDirectLast = !draft_.isRun() || draft_.dns.dns_final_out == Tag::Direct;
                if (draft_.isRun() && isDirectLast && ground.hasProxySites) rules_.sendSites(Place::Then, ground.proxy, remote_);
                rules_.send(Place::Then, QJsonObject(), isDirectLast ? direct_ : remote_);
            }

            [[nodiscard]] QJsonObject section() const {
                const auto &settings = Settings();
                QJsonObject dns{{"servers"_L1, servers_},
                                {"rules"_L1, rules_.all()},
                                {"cache_capacity"_L1, settings.dns_cache_capacity}};
                if (settings.dns_disable_cache) dns.insert("disable_cache"_L1, true);
                if (settings.dns_disable_expire) dns.insert("disable_expire"_L1, true);
                if (settings.dns_reverse_mapping) dns.insert("reverse_mapping"_L1, true);
                if (draft_.dns.fake_dns) dns.insert("independent_cache"_L1, true);
                if (!settings.dns_query_timeout.isEmpty()) dns.insert("timeout"_L1, settings.dns_query_timeout);
                // The core refuses a stale answer together with either of the cache switches.
                if (settings.dns_optimistic && !settings.dns_disable_cache && !settings.dns_disable_expire) {
                    const auto &timeout = settings.dns_optimistic_timeout;
                    dns.insert("optimistic"_L1, timeout.isEmpty()
                                                    ? QJsonValue(true)
                                                    : QJsonValue(QJsonObject{{"enabled"_L1, true}, {"timeout"_L1, timeout}}));
                }
                return dns;
            }

            const Draft &draft_;
            const HopNeeds &needs_;
            const QStringList &vpnAuxiliaries_;
            const QStringList directAddresses_;
            const QStringList remoteAddresses_;
            const DnsRole direct_;
            DnsRole remote_; // the strict tunnel's server, once there is one
            QJsonArray servers_;
            DnsRules rules_;
        };
    } // namespace

    QJsonObject DirectResolver() {
        return {{"server"_L1, Tag::DnsDirect}, {"strategy"_L1, getDirectDomainStrategy()}};
    }

    QString EchResolverTag(const QString &resolver) {
        const auto digest = QCryptographicHash::hash(resolver.toUtf8(), QCryptographicHash::Sha256);
        return Tag::DnsEchPrefix + u'-' + QString::fromLatin1(digest.toHex().first(8));
    }

    bool HasOwnDnsObject(const Draft &draft) {
        return draft.isRun() && !draft.isDnsOfRoute && Settings().use_dns_object;
    }

    void WriteDns(Draft &draft, const HopNeeds &needs, const QStringList &vpnAuxiliaries) {
        draft.result->coreConfig.insert("dns"_L1, HasOwnDnsObject(draft)
                                                      ? QString2QJsonObject(Settings().dns_object)
                                                      : DnsWriter(draft, needs, vpnAuxiliaries).write());
    }

    void AddEchServers(Draft &draft, const HopNeeds &needs) {
        if (needs.echResolvers.isEmpty()) return;
        auto dns = draft.result->coreConfig.value("dns"_L1).toObject();
        auto servers = dns.value("servers"_L1).toArray();
        QSet<QString> present;
        for (const auto &server: std::as_const(servers)) present.insert(server.toObject().value("tag"_L1).toString());
        for (const auto &[tag, address]: needs.echResolvers.asKeyValueRange()) {
            if (!present.contains(tag)) servers.append(echServer(draft, tag, address));
        }
        dns.insert("servers"_L1, servers);
        draft.result->coreConfig.insert("dns"_L1, dns);
    }
} // namespace Configs::Building
