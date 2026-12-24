// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Listeners.h"

#include "include/validation/Validation.h"

#include <QHostInfo>

#include <algorithm>
#include <optional>

namespace Headless::Preflight {
    namespace {
        // As the core reads it: an address, not a name. The brackets are ours; people know them from links.
        std::optional<QHostAddress> addressIn(const QString &setting) {
            auto text = setting.trimmed();
            if (text.isEmpty()) return QHostAddress(QHostAddress::LocalHost);
            if (text.startsWith(QLatin1Char('[')) && text.endsWith(QLatin1Char(']'))) text = text.mid(1, text.size() - 2);
            QHostAddress address;
            return address.setAddress(text) ? std::optional(address) : std::nullopt;
        }

        // The core listens on the first IPv4 address of a name, or on its first address when there is none.
        std::optional<QHostAddress> addressOfHost(const QString &name) {
            const auto addresses = QHostInfo::fromName(name).addresses();
            if (addresses.isEmpty()) return std::nullopt;
            const auto isIPv4 = [](const QHostAddress &address) { return address.protocol() == QAbstractSocket::IPv4Protocol; };
            const auto found = std::find_if(addresses.begin(), addresses.end(), isIPv4);
            return found != addresses.end() ? *found : addresses.first();
        }

        bool isForEveryAddress(const QHostAddress &address) {
            return address == QHostAddress::Any || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6;
        }

        QString pickAnother(const QString &command) {
            return QStringLiteral("pick another: ") + command;
        }
    } // namespace

    bool meetsAddress(const QHostAddress &one, const QHostAddress &other) {
        return isForEveryAddress(one) || isForEveryAddress(other) || one.isEqual(other, QHostAddress::TolerantConversion);
    }

    QString Listener::where() const {
        // Whoever listens on every IPv6 address gets the IPv4 ones as well.
        const auto endpoint = address == QHostAddress::AnyIPv6 ? QStringLiteral("*:") + QString::number(port) : ApiPort{address, quint16(port)}.text();
        return isUdp ? endpoint + QStringLiteral("/udp") : endpoint;
    }

    bool Listener::collidesWith(const Listener &other) const {
        return port == other.port && isUdp == other.isUdp && name != other.name && meetsAddress(address, other.address);
    }

    QList<Listener> ListenerList::collect(const ApiPlan &api) {
        addApi(api);
        addMixedProxy();
        addDnsServer();
        addClashApi();
        addSingBoxApi();
        return m_listeners;
    }

    void ListenerList::addApi(const ApiPlan &api) {
        if (!api.isOn()) return m_report.add({Verdict::Info, QStringLiteral("port: the FenOsa API is off (%1)").arg(api.source()), {}});
        m_listeners << Listener{.name = QStringLiteral("the FenOsa API, ") + api.source(),
                                .address = api.port().address,
                                .port = api.port().port,
                                .program = Listener::Program::FenOsa,
                                .change = pickAnother(QStringLiteral("--api-listen 127.0.0.1:PORT"))};
    }

    void ListenerList::addMixedProxy() {
        if (m_settings.disable_mixed_inbound) {
            return m_report.add({Verdict::Info, QStringLiteral("port: the mixed proxy is off in the settings"), {}});
        }
        if (m_settings.random_inbound_port) {
            return m_report.add({Verdict::Info, QStringLiteral("port: the mixed proxy takes a random free port at each start"), {}});
        }
        const auto address = addressIn(m_settings.inbound_address);
        if (!address) {
            return m_report.add({Verdict::Failure,
                                 QStringLiteral("port: the mixed proxy listen address \"%1\" is not an IP address, so profiles fail to start")
                                     .arg(m_settings.inbound_address),
                                 {QStringLiteral("fenosactl settings set inbound_address=127.0.0.1")}});
        }
        m_listeners << Listener{.name = QStringLiteral("the mixed proxy, inbound_port"),
                                .address = *address,
                                .port = m_settings.inbound_socks_port,
                                .change = pickAnother(QStringLiteral("fenosactl settings set inbound_port=PORT"))};
    }

    void ListenerList::addDnsServer() {
        for (const bool isUdp : {false, true}) {
            m_listeners << Listener{.name = QStringLiteral("the core's DNS server, dns_in_port"),
                                    .address = QHostAddress(QHostAddress::LocalHost),
                                    .port = m_settings.core_dns_in_port,
                                    .isUdp = isUdp,
                                    .change = pickAnother(QStringLiteral("fenosactl settings set dns_in_port=PORT"))};
        }
    }

    void ListenerList::addClashApi() {
        if (m_settings.core_box_clash_api <= 0) return;
        const auto &setting = m_settings.core_box_clash_listen_addr;
        const auto host = setting.trimmed();
        auto name = QStringLiteral("the Clash API, clash_api_port");
        auto address = addressIn(setting);
        QString mistake;
        if (!address && !Validation::Host(host, Validation::Empty::Allowed).isEmpty()) {
            mistake = QStringLiteral("port: the Clash API listen address \"%1\" is neither an IP address nor a host name, so profiles fail to start").arg(setting);
        } else if (!address) {
            address = addressOfHost(host);
            name += QStringLiteral(", ") + host;
            if (!address) mistake = QStringLiteral("port: the Clash API listen address \"%1\" does not resolve, so profiles fail to start").arg(host);
        }
        if (!mistake.isEmpty()) {
            return m_report.add({Verdict::Failure, mistake,
                                 {QStringLiteral("fenosactl settings set clash_listen_addr=127.0.0.1, or turn the Clash API off: fenosactl settings set "
                                                 "clash_api_port=0")}});
        }
        m_listeners << Listener{.name = name,
                                .address = *address,
                                .port = m_settings.core_box_clash_api,
                                .change = pickAnother(QStringLiteral("fenosactl settings set clash_api_port=PORT (0 turns the Clash API off)"))};
    }

    void ListenerList::addSingBoxApi() {
        if (m_settings.core_box_api_port <= 0) return;
        m_listeners << Listener{.name = QStringLiteral("the sing-box API, singbox_api_port"),
                                .address = QHostAddress(QHostAddress::LocalHost),
                                .port = m_settings.core_box_api_port,
                                .change = pickAnother(QStringLiteral("fenosactl settings set singbox_api_port=PORT (0 turns the sing-box API off)"))};
    }
} // namespace Headless::Preflight
