// FenOsa · 2026-12-23 · GPL-3.0
#include <QJsonArray>
#include <QRegularExpression>

#include <cmath>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/HysteriaRules.h"
#include "include/configs/outbounds/HysteriaSettings.h"
#include "include/configs/outbounds/HysteriaSpeed.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Go also takes a key in another letter case when there is none in the right one.
        QJsonValue inAnyCase(const QJsonObject &object, const QString &key) {
            if (object.contains(key)) return object.value(key);
            for (auto item = object.begin(); item != object.end(); ++item) {
                if (item.key().compare(key, Qt::CaseInsensitive) == 0) return item.value();
            }
            return QJsonValue::Undefined;
        }

        QString finalmaskText(const QJsonValue &value) {
            return value.isDouble() ? QString::number(value.toDouble()) : value.toString();
        }

        struct FinalmaskRange {
            int least = 0, most = 0;
        };

        // A number, or "a-b" in either order. Nothing for what Xray would not read.
        std::optional<FinalmaskRange> finalmaskRange(const QJsonValue &value) {
            if (value.isUndefined() || value.isNull()) return FinalmaskRange{};
            if (value.isDouble()) {
                const double number = value.toDouble();
                if (number != std::trunc(number) || std::abs(number) > INT_MAX) return {};
                return FinalmaskRange{int(number), int(number)};
            }
            if (!value.isString()) return {};
            const auto text = value.toString().trimmed();
            if (text.isEmpty()) return FinalmaskRange{};
            static const QRegularExpression form(u"^(\\d{1,9})(?:-(\\d{1,9}))?$"_s);
            const auto found = form.match(text);
            if (!found.hasMatch()) return {};
            const int one = found.captured(1).toInt();
            const int other = found.hasCaptured(2) ? found.captured(2).toInt() : one;
            return FinalmaskRange{std::min(one, other), std::max(one, other)};
        }

        // Bits per second there, in any letter case. Panels write a plain number of megabits for other clients.
        int finalmaskSpeed(const QJsonValue &value, const QString &field) {
            if (value.isDouble()) return MbpsFromText(QString::number(value.toDouble(), 'g', 15), field);
            return value.isString() ? MbpsFromText(value.toString().toLower(), field) : 0;
        }

        // A number, or a list like "1000,2000-3000".
        QStringList finalmaskPorts(const QJsonValue &value) {
            return HysteriaPorts(value.isDouble() ? QStringList{QString::number(value.toInteger())} : value.toString().split(u','));
        }

        class FinalmaskReader {
        public:
            explicit FinalmaskReader(hysteria &server) : server(server) {}

            void read(const QJsonObject &finalmask, const QString &key) {
                const auto masks = finalmask.value("udp"_L1).toArray();
                for (qsizetype i = 0; i < masks.size(); ++i) {
                    const auto mask = masks.at(i).toObject(), settings = mask.value("settings"_L1).toObject();
                    const auto type = mask.value("type"_L1).toString(), field = "%1.udp[%2]"_L1.arg(key, QString::number(i));
                    if (type == "salamander"_L1) readDisguise(settings, field);
                    else if (type == "udphop"_L1) readHopping(settings, field);
                }
                if (const auto params = inAnyCase(finalmask, u"quicParams"_s); params.isObject()) readQuic(params.toObject(), key + ".quicParams"_L1);
            }

        private:
            // With a packet size it is what the core calls gecko.
            void readDisguise(const QJsonObject &settings, const QString &field) {
                if (hasDisguise) {
                    ParseDiag::Error(field,
                                     ValidationText::tr("sing-box cannot run this Xray mask, and the server needs it. Import the server's Xray configuration instead."),
                                     u"salamander"_s);
                    return;
                }
                hasDisguise = true;
                const auto given = inAnyCase(settings, u"packetSize"_s);
                const auto text = finalmaskText(given), gecko = u"gecko"_s;
                const auto size = finalmaskRange(given);
                if (!size) AcceptOptional(field + ".settings.packetSize"_L1, Validation::IntOrRange(text, 1, 2048, Validation::Empty::Required), text);
                const bool isGecko = size && size->most > 0;

                if (!server.isDisguised()) {
                    server.obfs = inAnyCase(settings, u"password"_s).toString();
                    server.obfs_type = isGecko ? gecko : u"salamander"_s;
                } else if (isGecko && server.obfs_type == "salamander"_L1) {
                    ParseDiag::Warn(field, ValidationText::tr("Its packetSize turns the link's salamander obfuscation into gecko, as Xray runs it."), text);
                    server.obfs_type = gecko;
                }
                if (!isGecko || server.obfs_type != gecko || server.min_packet_size != 0 || server.max_packet_size != 0) return;
                server.min_packet_size = size->least;
                server.max_packet_size = size->most;
            }

            void readHopping(const QJsonObject &settings, const QString &field) {
                hasHopping = true;
                QStringList modes;
                for (const auto &mode : inAnyCase(settings, u"mode"_s).toString().toLower().split(u',')) modes << mode.trimmed();
                const auto ports = finalmaskPorts(inAnyCase(settings, u"remotePorts"_s));
                // Any other mode only changes the port on this side.
                const bool isPeriodic = modes.contains("intervalremote"_L1);
                if (ports.isEmpty() || !(isPeriodic || modes.contains("perconnremote"_L1))) {
                    ParseDiag::Warn(field,
                                    ValidationText::tr("sing-box does not run this Xray mask, so it was dropped; the server accepts the connection without it."),
                                    u"udphop"_s);
                    return;
                }
                const auto inside = field + ".settings"_L1;
                takeHops(ports, isPeriodic ? inAnyCase(settings, u"interval"_s) : QJsonValue(), inside);
                QStringList addresses;
                for (const auto &address : inAnyCase(settings, u"remoteIPs"_s).toArray()) addresses << address.toString();
                if (addresses.isEmpty()) return;
                ParseDiag::Warn(inside + ".remoteIPs"_L1, ValidationText::tr("sing-box hops between ports only, so these addresses were dropped."), addresses.join(u','));
            }

            void takeHops(const QStringList &ports, const QJsonValue &interval, const QString &field) {
                if (server.server_ports.isEmpty()) server.server_ports = ports;
                if (!server.hop_interval.isEmpty()) return;
                const auto seconds = finalmaskRange(interval);
                const auto refuse = [&](const QString &message) { AcceptOptional(field + ".interval"_L1, message, finalmaskText(interval)); };
                if (!seconds) return refuse(ValidationText::tr("Not a number of seconds such as 30, or a range such as 30-60."));
                if (seconds->most <= 0) return;
                // Xray does not take these either.
                if (seconds->least < 5) return refuse(ValidationText::tr("Port hopping needs at least 5s between hops, for example 30s."));
                server.hop_interval = QString::number(seconds->least) + u's';
                if (seconds->most > seconds->least && server.hop_interval_max.isEmpty()) server.hop_interval_max = QString::number(seconds->most) + u's';
            }

            void readQuic(const QJsonObject &params, const QString &field) {
                // Where older versions of Xray had the hopping.
                const auto hop = inAnyCase(params, u"udpHop"_s);
                const auto ports = finalmaskPorts(inAnyCase(hop.toObject(), u"ports"_s));
                if (!hasHopping && !ports.isEmpty()) takeHops(ports, inAnyCase(hop.toObject(), u"interval"_s), field + ".udpHop"_L1);
                readSpeeds(params, field);
                const auto profile = u"bbrProfile"_s;
                if (server.bbr_profile.isEmpty()) {
                    HysteriaSettings(false).take(server, u"bbr_profile"_s, inAnyCase(params, profile).toString().toLower(), field + u'.' + profile);
                }
                auto &quic = server.quic;
                const auto fill = [](QString &into, qint64 number, const QString &unit) {
                    if (into.isEmpty() && number > 0) into = QString::number(number) + unit;
                };
                fill(quic.idle_timeout, inAnyCase(params, u"maxIdleTimeout"_s).toInteger(), u"s"_s);
                fill(quic.keep_alive_period, inAnyCase(params, u"keepAlivePeriod"_s).toInteger(), u"s"_s);
                // There a window grows from the first size to the last. The core has one size, so it gets the last.
                const auto window = [&params](const QString &largest, const QString &first) {
                    const auto bytes = inAnyCase(params, largest).toInteger();
                    return bytes > 0 ? bytes : inAnyCase(params, first).toInteger();
                };
                fill(quic.stream_receive_window, window(u"maxStreamReceiveWindow"_s, u"initStreamReceiveWindow"_s), {});
                fill(quic.connection_receive_window, window(u"maxConnectionReceiveWindow"_s, u"initConnectionReceiveWindow"_s), {});
                if (inAnyCase(params, u"disablePathMTUDiscovery"_s).toBool() && !quic.disable_path_mtu_discovery) quic.disable_path_mtu_discovery = true;
                if (inAnyCase(params, u"disableChromeParrot"_s).toBool()) server.disable_chrome_parrot = true;
            }

            // The core sends at the speed it is told to whenever there is one, so the other ways to send go without.
            void readSpeeds(const QJsonObject &params, const QString &field) {
                static const QStringList known{u"brutal"_s, u"force-brutal"_s, u"bbr"_s, u"reno"_s};
                const auto name = field + ".congestion"_L1;
                const auto way = inAnyCase(params, u"congestion"_s).toString().trimmed().toLower();
                AcceptOptional(name, Validation::OneOf(way, known), way);
                if (server.up_mbps == 0 && way == "reno"_L1) {
                    ParseDiag::Warn(name, ValidationText::tr("sing-box has no Reno congestion control, so BBR is used."), way);
                } else if (server.up_mbps == 0 && way != "bbr"_L1) {
                    server.up_mbps = finalmaskSpeed(inAnyCase(params, u"brutalUp"_s), field + ".brutalUp"_L1);
                }
                if (server.down_mbps == 0) server.down_mbps = finalmaskSpeed(inAnyCase(params, u"brutalDown"_s), field + ".brutalDown"_L1);
            }

            hysteria &server;
            bool hasDisguise = false, hasHopping = false;
        };
    }

    void ReadHysteriaFinalmask(hysteria &server, const QJsonObject &finalmask, const QString &key) {
        FinalmaskReader(server).read(finalmask, key);
    }
} // namespace Configs
