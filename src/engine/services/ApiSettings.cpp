// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/ApiSettings.h"

#include "include/configs/DnsAddress.h"
#include "include/database/Choices.h"
#include "include/database/SettingsSchema.h"
#include "include/engine/services/FieldReader.h"
#include "include/validation/Validation.h"

#include <algorithm>
#include <limits>
#include <utility>
#include <variant>

using namespace Qt::StringLiterals;

namespace Engine {
    namespace {
        using Configs::SettingsValues;
        using Configs::SettingsSchema::IntRange;

        template<typename T>
        const Configs::SettingsSchema::Key &savedKey(T SettingsValues::*member) {
            const auto &keys = Configs::SettingsSchema::Keys();
            return *std::ranges::find_if(keys, [member](const auto &key) {
                const auto *own = std::get_if<T SettingsValues::*>(&key.member);
                return own != nullptr && *own == member;
            });
        }

        QString complain(const QString &name, const QString &rule) { return u"\"%1\" %2"_s.arg(name, rule); }

        // Empty for a whole number that `isFine` accepts, otherwise what the number must be.
        template<typename Test>
        QString numberProblem(const QString &name, const QJsonValue &json, const QString &rule, const Test &isFine) {
            const auto number = ExactInteger(json);
            if (!number) return complain(name, u"must be an integer"_s);
            return isFine(*number) ? QString() : complain(name, rule);
        }

        int asInt(const QJsonValue &json) { return static_cast<int>(json.toDouble()); }

        ApiSetting flag(const QString &name, bool SettingsValues::*member) {
            return {.name = name,
                    .saved = {savedKey(member).name},
                    .read = [member](const SettingsValues &values) { return QJsonValue(values.*member); },
                    .problem = [name](const QJsonValue &json) { return json.isBool() ? QString() : complain(name, u"must be true or false"_s); },
                    .write = [member](SettingsValues &values, const QJsonValue &json) { values.*member = json.toBool(); }};
        }

        // For a setting that is saved the other way round.
        ApiSetting invertedFlag(const QString &name, bool SettingsValues::*member) {
            auto setting = flag(name, member);
            setting.read = [member](const SettingsValues &values) { return QJsonValue(!(values.*member)); };
            setting.write = [member](SettingsValues &values, const QJsonValue &json) { values.*member = !json.toBool(); };
            return setting;
        }

        ApiSetting number(const QString &name, int SettingsValues::*member) {
            constexpr IntRange any{std::numeric_limits<int>::min(), std::numeric_limits<int>::max()};
            const auto &key = savedKey(member);
            const auto range = key.range.value_or(any);
            const auto rule = u"must be from %1 to %2"_s.arg(QString::number(range.min), QString::number(range.max));
            return {.name = name,
                    .saved = {key.name},
                    .read = [member](const SettingsValues &values) { return QJsonValue(values.*member); },
                    .problem = [name, range, rule](const QJsonValue &json) {
                        return numberProblem(name, json, rule, [range](qint64 n) { return n >= range.min && n <= range.max; });
                    },
                    .write = [member](SettingsValues &values, const QJsonValue &json) { values.*member = asInt(json); }};
        }

        // Text without spaces around it, as the windows save it too.
        ApiSetting text(const QString &name, QString SettingsValues::*member, const QString &rule, std::function<bool(const QString &)> isFine) {
            return {.name = name,
                    .saved = {savedKey(member).name},
                    .read = [member](const SettingsValues &values) { return QJsonValue(values.*member); },
                    .problem = [name, rule, isFine = std::move(isFine)](const QJsonValue &json) {
                        if (!json.isString()) return complain(name, u"must be a string"_s);
                        return isFine(json.toString().trimmed()) ? QString() : complain(name, rule);
                    },
                    .write = [member](SettingsValues &values, const QJsonValue &json) { values.*member = json.toString().trimmed(); }};
        }

        ApiSetting choice(const QString &name, QString SettingsValues::*member, const QStringList &choices) {
            return text(name, member, u"must be one of: %1"_s.arg(choices.join(", "_L1)),
                        [choices](const QString &value) { return choices.contains(value); });
        }

        // Minutes between updates, 0 for none. What is switched off is saved as a negative number, so that the window can offer the
        // same interval again.
        ApiSetting interval(const QString &name, int SettingsValues::*member, int least, int usual) {
            constexpr int longest = 525600; // a year
            const auto rule = u"must be 0 (off) or from %1 to %2 minutes"_s.arg(QString::number(least), QString::number(longest));
            return {.name = name,
                    .saved = {savedKey(member).name},
                    .read = [member, least](const SettingsValues &values) { return QJsonValue(values.*member >= least ? values.*member : 0); },
                    .problem = [name, rule, least](const QJsonValue &json) {
                        return numberProblem(name, json, rule, [least](qint64 n) { return n == 0 || (n >= least && n <= longest); });
                    },
                    .write = [member, least, usual](SettingsValues &values, const QJsonValue &json) {
                        const int kept = qAbs(values.*member) >= least ? qAbs(values.*member) : usual;
                        const int minutes = asInt(json);
                        values.*member = minutes != 0 ? minutes : -kept;
                    }};
        }

        // A port to listen on, 0 for none. Saved in the same way.
        ApiSetting optionalPort(const QString &name, int SettingsValues::*member) {
            return {.name = name,
                    .saved = {savedKey(member).name},
                    .read = [member](const SettingsValues &values) { return QJsonValue(qMax(values.*member, 0)); },
                    .problem = [name](const QJsonValue &json) {
                        return numberProblem(name, json, u"must be 0 (off) or from 1 to 65535"_s, [](qint64 n) { return n >= 0 && n <= 65535; });
                    },
                    .write = [member](SettingsValues &values, const QJsonValue &json) {
                        const int port = asInt(json);
                        values.*member = port != 0 ? port : -qAbs(values.*member);
                    }};
        }

        // The user wants this port. With random ones it would be another at the next launch.
        ApiSetting inboundPort() {
            auto setting = number(u"inbound_port"_s, &SettingsValues::inbound_socks_port);
            setting.saved << savedKey(&SettingsValues::random_inbound_port).name;
            setting.write = [](SettingsValues &values, const QJsonValue &json) {
                values.inbound_socks_port = asInt(json);
                values.random_inbound_port = false;
            };
            return setting;
        }

        bool isDnsList(const QString &value) { return Configs::DnsAddressListProblem(value).isEmpty(); }
        bool isHostOrEmpty(const QString &value) { return Validation::Host(value, Validation::Empty::Allowed).isEmpty(); }
        bool isWebAddress(const QString &value) {
            return Validation::Url(value, {u"http"_s, u"https"_s}, Validation::Empty::Required).isEmpty();
        }

        std::vector<ApiSetting> makeSettings() {
            using S = SettingsValues;
            const auto dnsRule = u"must be one or more comma-separated DNS addresses, each local, dhcp://auto, dhcp://<interface>, "
                                 "udp|tcp|tls|quic://host[:port], https|h3://host[:port][/path] or host[:port]; "
                                 "several are queried together and the first answer wins"_s;
            return {
                flag(u"remember_enable"_s, &S::remember_enable),
                choice(u"log_level"_s, &S::log_level, {u"trace"_s, u"debug"_s, u"info"_s, u"warn"_s, u"error"_s, u"fatal"_s, u"panic"_s}),
                choice(u"xray_log_level"_s, &S::xray_log_level, Configs::XrayLogLevels),

                invertedFlag(u"inbound_enabled"_s, &S::disable_mixed_inbound),
                text(u"inbound_address"_s, &S::inbound_address, u"must be an IPv4 or IPv6 address, such as 127.0.0.1 or ::"_s,
                     [](const QString &value) { return Validation::Ip(value).isEmpty(); }),
                inboundPort(),

                text(u"test_url"_s, &S::test_latency_url, u"must be an http:// or https:// URL with a host"_s, isWebAddress),
                number(u"test_concurrency"_s, &S::test_concurrent),
                number(u"test_timeout_ms"_s, &S::url_test_timeout_ms),

                interval(u"sub_auto_update"_s, &S::sub_auto_update, 5, 5),
                flag(u"sub_respect_server_interval"_s, &S::sub_respect_server_interval),
                interval(u"route_auto_update"_s, &S::route_auto_update, 30, 1440),

                flag(u"kill_switch"_s, &S::kill_switch),
                flag(u"tun_strict_route"_s, &S::vpn_strict_route),
#ifdef Q_OS_LINUX
                flag(u"tun_auto_redirect"_s, &S::vpn_auto_redirect),
#endif
                number(u"tun_mtu"_s, &S::vpn_mtu),
                flag(u"tun_ipv6"_s, &S::vpn_ipv6),
                text(u"tun_ipv4_cidr"_s, &S::vpn_tun_ipv4_cidr, u"must be an IPv4 address with a prefix length, such as 172.19.0.1/24"_s,
                     [](const QString &value) { return Validation::Cidr(value, Validation::Family::V4).isEmpty(); }),
                text(u"tun_ipv6_cidr"_s, &S::vpn_tun_ipv6_cidr, u"must be an IPv6 address with a prefix length, such as fdfe:dcba:9876::1/96"_s,
                     [](const QString &value) { return Validation::Cidr(value, Validation::Family::V6).isEmpty(); }),

                number(u"dns_in_port"_s, &S::core_dns_in_port),
                flag(u"dns_in_lan"_s, &S::core_dns_in_lan),
                optionalPort(u"clash_api_port"_s, &S::core_box_clash_api),
                text(u"clash_listen_addr"_s, &S::core_box_clash_listen_addr,
                     u"must be empty (127.0.0.1) or a host name or IP address, without a scheme, port or spaces"_s, isHostOrEmpty),
                optionalPort(u"singbox_api_port"_s, &S::core_box_api_port),

                text(u"remote_dns"_s, &S::remote_dns, dnsRule, isDnsList),
                text(u"direct_dns"_s, &S::direct_dns, dnsRule, isDnsList),

                flag(u"ntp_enabled"_s, &S::enable_ntp),
                text(u"ntp_server"_s, &S::ntp_server_address, u"must be empty or a host name or IP address, without a scheme, port or spaces"_s,
                     isHostOrEmpty),
                text(u"ntp_interval"_s, &S::ntp_interval, u"must be a duration such as 30m or 1h (units ns, us, ms, s, m, h, d)"_s,
                     [](const QString &value) { return Validation::Duration(value, {Validation::Empty::Required}).isEmpty(); }),
            };
        }
    }

    const std::vector<ApiSetting> &ApiSettings() {
        static const auto settings = makeSettings();
        return settings;
    }

    const ApiSetting *FindApiSetting(const QString &name) {
        const auto &all = ApiSettings();
        const auto found = std::ranges::find(all, name, &ApiSetting::name);
        return found == all.end() ? nullptr : &*found;
    }
}
