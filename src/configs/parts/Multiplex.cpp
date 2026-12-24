// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Multiplex.h"

#include <QRegularExpression>

#include <algorithm>
#include <climits>
#include <cmath>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/parts/Wire.h"
#include "include/configs/common/utils.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<Multiplex> &multiplexSettings() {
            using Wire::Setting;
            static const Wire::Table<Multiplex> table{u"multiplex"_s, {
                Setting("enabled", &Multiplex::enabled).inLinks("mux"),
                Setting("protocol", &Multiplex::protocol).inLinks("mux_protocol").trimmed().may(Validation::Rules::OneOf({u"smux"_s, u"yamux"_s, u"h2mux"_s})),
                Setting("max_connections", &Multiplex::max_connections).inLinks("mux_max_connections"),
                Setting("min_streams", &Multiplex::min_streams).inLinks("mux_min_streams"),
                Setting("max_streams", &Multiplex::max_streams).inLinks("mux_max_streams"),
                Setting("padding", &Multiplex::padding).inLinks("mux_padding"),
            }};
            return table;
        }

        const Wire::Table<TcpBrutal> &brutalSettings() {
            using Wire::Setting;
            static const Wire::Table<TcpBrutal> table{
                Setting("enabled", &TcpBrutal::enabled).inLinks("brutal_enabled"),
                Setting("up_mbps", &TcpBrutal::up_mbps).inLinks("brutal_up_mbps"),
                Setting("down_mbps", &TcpBrutal::down_mbps).inLinks("brutal_down_mbps"),
            };
            return table;
        }

        // Clash writes a speed as "100" (Mbps), "30 Mbps" (bits) or "5 MBps" (bytes).
        int mbpsFromClash(const QString &field, const std::string &written) {
            const auto text = QString::fromStdString(written);
            if (text.trimmed().isEmpty()) return 0;
            static const QRegularExpression shape(u"^(\\d+)(?:\\s*([KMGT]?)([Bb])ps)?$"_s);
            const auto speed = shape.match(text.trimmed());
            if (!AcceptOptional(field, speed.hasMatch() ? QString() : ValidationText::tr("Not a speed such as 100 Mbps."), text)) return 0;

            const auto number = speed.captured(1).toDouble();
            if (number <= 0) return 0;
            const auto unit = speed.captured(3);
            const auto thousands = unit.isEmpty() ? 2 : speed.captured(2).isEmpty() ? 0 : 1 + "KMGT"_L1.indexOf(speed.captured(2));
            const auto bits = number * std::pow(1000.0, double(thousands)) * (unit == "B"_L1 ? 8 : 1);
            return static_cast<int>(std::clamp(std::round(bits / 1e6), 1.0, double(INT_MAX)));
        }
    }

    void TcpBrutal::readLink(const Wire::LinkIn &link) {
        brutalSettings().read(*this, link);
    }

    void TcpBrutal::readSaved(const QJsonObject &object) {
        brutalSettings().read(*this, object);
    }

    void TcpBrutal::writeLink(QUrlQuery &into) const {
        if (enabled) brutalSettings().write(*this, into);
    }

    QJsonObject TcpBrutal::saved() const {
        if (!enabled) return {};
        // The core refuses to start with one speed.
        return {{u"enabled"_s, true}, {u"up_mbps"_s, std::max(up_mbps, 1)}, {u"down_mbps"_s, std::max(down_mbps, 1)}};
    }

    void Multiplex::readLink(const Wire::LinkIn &link) {
        multiplexSettings().read(*this, link);
        brutal.readLink(link);
    }

    void Multiplex::readSaved(const QJsonObject &object) {
        enabled.reset();
        multiplexSettings().read(*this, object);
        brutal.readSaved(object.value("brutal"_L1).toObject());
    }

    void Multiplex::readClash(const clash::Entry &entry) {
        const auto &from = entry.smux;
        enabled = from.enabled;
        const auto name = QString::fromStdString(from.protocol);
        if (!name.isEmpty()) multiplexSettings().take(*this, u"protocol"_s, name, u"smux.protocol"_s);
        if (from.max_streams > 0) {
            max_streams = from.max_streams;
        } else {
            max_connections = from.max_connections;
            min_streams = from.min_streams;
        }
        padding = from.padding;
        if (!from.enabled) return;

        if (from.brutal_opts && from.brutal_opts->enabled) {
            brutal = {true, mbpsFromClash(u"smux.brutal-opts.up"_s, from.brutal_opts->up), mbpsFromClash(u"smux.brutal-opts.down"_s, from.brutal_opts->down)};
        }
        // Shadowsocks servers from Clash always carry UDP, the others unless told not to.
        const bool carriesUdp = entry.type == "ss" || entry.udp || !entry.has_udp;
        if (from.only_tcp && carriesUdp) {
            ParseDiag::Warn(u"smux.only-tcp"_s, ValidationText::tr("sing-box has no TCP-only multiplex, so UDP goes through the multiplex too instead of the protocol's own UDP."));
        }
    }

    void Multiplex::writeLink(QUrlQuery &into) const {
        if (enabled == true) {
            multiplexSettings().write(*this, into);
            brutal.writeLink(into);
        } else if (enabled == false) {
            into.addQueryItem(u"mux"_s, u"false"_s);
        }
    }

    QJsonObject Multiplex::saved() const {
        if (!enabled) return {};
        if (!*enabled) return {{u"enabled"_s, false}};
        QJsonObject object;
        multiplexSettings().write(*this, object);
        Wire::WritePart(object, u"brutal"_s, brutal.saved());
        return object;
    }

    bool Multiplex::isCustom() const {
        const bool hasOwn = !protocol.isEmpty() || max_connections > 0 || min_streams > 0 || max_streams > 0 || padding || brutal.enabled;
        return enabled == true && hasOwn;
    }

    BuildResult Multiplex::build() const {
        const auto &settings = Settings();
        if (!enabled.value_or(settings.mux_default_on)) return {};

        // The core reads the names that profiles are saved with.
        auto core = isCustom() ? *this : Multiplex();
        core.enabled = true;
        if (core.protocol.isEmpty()) core.protocol = settings.mux_protocol;
        if (core.max_connections > 0) {
            core.max_streams = 0;
        } else if (core.max_streams > 0) {
            core.min_streams = 0;
        } else if (settings.mux_mode == "max_connections"_L1) {
            core.max_connections = settings.mux_max_connections;
            core.min_streams = settings.mux_min_streams;
        } else {
            core.min_streams = 0;
            core.max_streams = settings.mux_concurrency;
        }
        if (!isCustom()) {
            core.padding = settings.mux_padding;
            core.brutal = {settings.mux_brutal, settings.mux_brutal_up_mbps, settings.mux_brutal_down_mbps};
        }
        return {core.saved(), {}};
    }

    void Multiplex::check(Validation::Issues &into) const {
        using Validation::Severity;
        const bool isOwn = isCustom();
        if (brutal.enabled && !isOwn) {
            into.append({Severity::Warning, u"multiplex.brutal"_s, ValidationText::tr("TCP Brutal only works with a custom multiplex. Set Multiplex to Custom.")});
        }
        if (!isOwn) return;
        multiplexSettings().check(*this, into);
        if (brutal.enabled && (brutal.up_mbps <= 0 || brutal.down_mbps <= 0)) {
            into.append({Severity::Warning, u"multiplex.brutal"_s, ValidationText::tr("TCP Brutal needs both speeds; a missing one is sent as 1 Mbps.")});
        }
    }
} // namespace Configs
