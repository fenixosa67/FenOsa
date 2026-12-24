// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/xrayMultiplex.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/database/DatabaseManager.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Xray reads the counts into 16 bits.
        constexpr int xrayMuxMost = 32767;

        struct XrayMuxCount {
            QLatin1StringView key, linkKey;
            std::optional<int> xrayMultiplex::*field;
            int XrayMuxSettings::*setting;
        };

        constexpr XrayMuxCount xrayMuxCounts[] = {
            {"concurrency"_L1, "mux_concurrency"_L1, &xrayMultiplex::concurrency, &XrayMuxSettings::concurrency},
            {"maxConnections"_L1, "mux_max_connections"_L1, &xrayMultiplex::maxConnections, &XrayMuxSettings::max_connections},
            {"xudpConcurrency"_L1, "mux_xudp_concurrency"_L1, &xrayMultiplex::xudpConcurrency, &XrayMuxSettings::xudp_concurrency},
        };

        QString xrayMuxCountProblem(const QString &text) {
            return Validation::Int(text, -1, xrayMuxMost);
        }

        // What happens to QUIC, which is UDP to port 443.
        QString xudpQuicProblem(const QString &choice) {
            return Validation::OneOf(choice, {u"reject"_s, u"allow"_s, u"skip"_s});
        }

        // A saved profile keeps what it holds.
        bool isTaken(const QString &field, const QString &problem, const QString &value) {
            return !ParseDiag::Active() || AcceptOptional(field, problem, value);
        }
    }

    // Up to now every server with Mux was saved with this value, which was the only one then.
    void xrayMultiplex::dropOldDefault() {
        if (!concurrency && !maxConnections && xudpConcurrency == 16 && xudpProxyUDP443.isEmpty()) xudpConcurrency.reset();
    }

    bool xrayMultiplex::hasOwnSettings() const {
        return concurrency || maxConnections || xudpConcurrency || !xudpProxyUDP443.isEmpty();
    }

    void xrayMultiplex::readLink(const Wire::LinkIn &link) {
        if (link.has(u"mux"_s)) {
            // "1" for "true", as everywhere in links.
            enabled = link.text(u"mux"_s).replace(u'1', "true"_L1) == "true"_L1;
            useDefault = false;
        }
        for (const auto &count : xrayMuxCounts) {
            const QString key = count.linkKey;
            const auto text = link.text(key).trimmed();
            if (!link.has(key) || !AcceptOptional(key, xrayMuxCountProblem(text), text)) continue;
            if (const auto value = Validation::ToInt(text)) this->*count.field = int(*value);
        }
        const auto key = u"mux_xudp_proxy_udp443"_s, choice = link.text(key).trimmed();
        if (link.has(key) && AcceptOptional(key, xudpQuicProblem(choice), choice)) xudpProxyUDP443 = choice;
        dropOldDefault();
    }

    void xrayMultiplex::readSaved(const QJsonObject &object) {
        if (object.contains("enabled"_L1)) {
            enabled = object["enabled"_L1].toBool();
            useDefault = false;
        }
        for (const auto &count : xrayMuxCounts) {
            const int value = object[count.key].toInt();
            const auto text = QString::number(value);
            if (object.contains(count.key) && isTaken("mux."_L1 + count.key, xrayMuxCountProblem(text), text)) this->*count.field = value;
        }
        if (object.contains("xudpProxyUDP443"_L1)) {
            const auto choice = object["xudpProxyUDP443"_L1].toString();
            if (isTaken(u"mux.xudpProxyUDP443"_s, xudpQuicProblem(choice), choice)) xudpProxyUDP443 = choice;
        }
        dropOldDefault();
    }

    void xrayMultiplex::readMultiplex(const QJsonObject &object) {
        XrayMuxSettings settings;
        for (const auto &count : xrayMuxCounts) {
            const int value = object[count.key].toInt();
            const auto text = QString::number(value);
            settings.*count.setting = isTaken("settings.multiplex."_L1 + count.key, Validation::Int(text, 0, xrayMuxMost), text) ? value : 0;
        }
        const auto choice = object["xudpProxyUDP443"_L1].toString();
        const bool isGiven = object.contains("xudpProxyUDP443"_L1);
        if (isGiven && isTaken(u"settings.multiplex.xudpProxyUDP443"_s, xudpQuicProblem(choice), choice) && !choice.isEmpty()) {
            settings.xudp_proxy_udp443 = choice;
        }

        useDefault = false;
        enabled = settings.concurrency > 0 || settings.xudp_concurrency > 0;
        // There 0 turns a kind off, which is -1 here for TCP.
        if (settings.concurrency <= 0) settings.concurrency = -1;
        // All of them are set, so that none comes from the program's settings.
        for (const auto &count : xrayMuxCounts) this->*count.field = enabled ? std::optional(settings.*count.setting) : std::nullopt;
        xudpProxyUDP443 = enabled ? settings.xudp_proxy_udp443 : QString();
    }

    void xrayMultiplex::readClash(const clash::Entry &entry) {
        const auto &mux = entry.smux;
        enabled = mux.enabled;
        useDefault = false;
        if (mux.max_streams > 0) {
            concurrency = mux.max_streams;
        } else if (mux.max_connections > 0) {
            // With a limit, another connection is opened when all have this many streams.
            maxConnections = mux.max_connections;
            if (mux.min_streams > 0) concurrency = mux.min_streams;
        }
    }

    void xrayMultiplex::writeLink(QUrlQuery &into) const {
        if (useDefault) return;
        into.addQueryItem(u"mux"_s, enabled ? u"true"_s : u"false"_s);
        if (!enabled) return;
        for (const auto &count : xrayMuxCounts) {
            if (const auto &value = this->*count.field) into.addQueryItem(count.linkKey, QString::number(*value));
        }
        if (!xudpProxyUDP443.isEmpty()) into.addQueryItem(u"mux_xudp_proxy_udp443"_s, queryText(xudpProxyUDP443));
    }

    QJsonObject xrayMultiplex::saved() const {
        if (useDefault) return {};
        QJsonObject object{{u"enabled"_s, enabled}};
        if (!enabled) return object;
        for (const auto &count : xrayMuxCounts) {
            if (const auto &value = this->*count.field) object.insert(count.key, *value);
        }
        if (!xudpProxyUDP443.isEmpty()) object.insert("xudpProxyUDP443"_L1, xudpProxyUDP443);
        return object;
    }

    QJsonObject xrayMultiplex::build(bool isOnByDefault) const {
        if (useDefault ? !isOnByDefault : !enabled) return {};
        auto settings = XrayMuxSettings::Preset();
        if (!useDefault) {
            for (const auto &count : xrayMuxCounts) settings.*count.setting = (this->*count.field).value_or(settings.*count.setting);
            if (!xudpProxyUDP443.isEmpty()) settings.xudp_proxy_udp443 = xudpProxyUDP443;
        }
        return settings.Build();
    }

    void xrayMultiplex::check(Validation::Issues &into) const {
        if (useDefault || !enabled || !hasOwnSettings()) return;
        const auto fail = [&into](const QString &key, const QString &problem, const QString &value) {
            if (!problem.isEmpty()) into.append({Validation::Severity::Error, "mux."_L1 + key, problem, value});
        };
        for (const auto &count : xrayMuxCounts) {
            if (const auto &value = this->*count.field) fail(count.key, xrayMuxCountProblem(QString::number(*value)), QString::number(*value));
        }
        fail(u"xudpProxyUDP443"_s, xudpQuicProblem(xudpProxyUDP443), xudpProxyUDP443);
    }

    XrayMuxSettings XrayMuxSettings::Preset() {
        const auto &settings = *dataManager->settingsRepo;
        return {settings.xray_mux_concurrency, settings.xray_mux_max_connections, settings.xray_mux_xudp_concurrency, settings.xray_mux_xudp_proxy_udp443};
    }

    QJsonObject XrayMuxSettings::Build() const {
        // Here 0 turns a kind off. UDP without a count of its own shares the connections of TCP; a single stream keeps it out of them.
        const int tcp = concurrency < 0 ? 0 : concurrency == 0 ? 8 : concurrency;
        const int udp = xudp_concurrency >= 0 ? xudp_concurrency : tcp > 0 ? 1 : 0;
        if (tcp == 0 && udp == 0) return {};
        QJsonObject object;
        const std::pair<QString, int> counts[] = {{u"concurrency"_s, tcp}, {u"xudpConcurrency"_s, udp}, {u"maxConnections"_s, max_connections}};
        for (const auto &[key, count] : counts) {
            if (count > 0) object.insert(key, count);
        }
        if (!xudp_proxy_udp443.isEmpty()) object.insert("xudpProxyUDP443"_L1, xudp_proxy_udp443);
        return object;
    }
}
