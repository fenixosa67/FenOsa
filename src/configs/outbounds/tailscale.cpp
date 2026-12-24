// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/tailscale.h"

#include <QHostAddress>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<tailscale> &tailscaleSettings() {
            using Wire::Setting;
            static const Wire::Table<tailscale> table{
                Setting("auth_key", &tailscale::auth_key),
                Setting("control_url", &tailscale::control_url).must(Validation::Rules::Url({u"https"_s, u"http"_s})),
                Setting("ephemeral", &tailscale::ephemeral),
                Setting("hostname", &tailscale::hostname),
                Setting("accept_routes", &tailscale::accept_routes),
                Setting("exit_node", &tailscale::exit_node),
                Setting("exit_node_allow_lan_access", &tailscale::exit_node_allow_lan_access),
                Setting("advertise_routes", &tailscale::advertise_routes),
                Setting("advertise_exit_node", &tailscale::advertise_exit_node),
                Setting("globalDNS", &tailscale::globalDNS).inLinks("global_dns").readAs({u"globalDNS"_s, u"global_dns"_s}),
            };
            return table;
        }

        // Older versions saved an empty route for an empty field. The core refuses that, as it does a wrong one.
        QStringList usableRoutes(const QStringList &routes) {
            QStringList usable;
            for (const auto &text : routes) {
                const auto route = text.trimmed();
                if (route.isEmpty()) continue;
                // Only an import may drop what is wrong. In a saved profile the user is told about it.
                if (!ParseDiag::Active() || AcceptOptional(u"advertise_routes"_s, Checks::TailscaleRoute(route), route)) usable << route;
            }
            return usable;
        }
    }

    namespace Checks {
        QString TailscaleRoute(const QString &route) {
            if (const auto message = Validation::Cidr(route); !message.isEmpty()) return message;
            const auto parts = route.trimmed().split(u'/');
            const QHostAddress network(parts.first());
            const bool isUnspecified = network == QHostAddress(QHostAddress::AnyIPv4) || network == QHostAddress(QHostAddress::AnyIPv6);
            return isUnspecified && parts.last() == "0"_L1 ? ValidationText::tr("Do not advertise the default route; tick Advertise exit node instead.") : QString();
        }
    }

    bool tailscale::readLink(const Wire::LinkIn &from) {
        if (!from.isValid() || !Server::readLink(from)) return false;
        // The host only fills its place in the link. Kept, it would tell this node from its own saved copy.
        server.clear();
        server_port = 0;
        tailscaleSettings().read(*this, from);
        advertise_routes = usableRoutes(advertise_routes);
        return true;
    }

    bool tailscale::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "tailscale"_L1) return false;
        Server::readSaved(object);
        tailscaleSettings().read(*this, object);
        advertise_routes = usableRoutes(advertise_routes);
        return true;
    }

    bool tailscale::readClash(const clash::Entry &entry) {
        if (entry.type != "tailscale") return false;
        const auto text = [](const std::string &value) { return QString::fromStdString(value).trimmed(); };
        name = QString::fromStdString(entry.name);
        auth_key = text(entry.auth_key);
        // Without one it is Tailscale's own network, as in Clash.
        if (const auto url = text(entry.control_url); !url.isEmpty()) control_url = url;
        hostname = text(entry.hostname);
        exit_node = text(entry.exit_node);
        ephemeral = entry.ephemeral;
        accept_routes = entry.accept_routes.value_or(accept_routes);
        exit_node_allow_lan_access = entry.exit_node_allow_lan_access.value_or(exit_node_allow_lan_access);
        return true;
    }

    QString tailscale::link() const {
        QUrlQuery settings, escaped;
        tailscaleSettings().write(*this, settings);
        // Keys and addresses have always been escaped in full here.
        for (const auto &[key, value] : settings.queryItems(QUrl::FullyDecoded)) escaped.addQueryItem(key, QUrl::toPercentEncoding(value));

        QUrl url;
        url.setScheme(u"ts"_s);
        url.setHost(u"tailscale"_s);
        if (!escaped.isEmpty()) url.setQuery(escaped);
        if (!name.isEmpty()) url.setFragment(name, QUrl::DecodedMode);
        return url.toString(QUrl::FullyEncoded);
    }

    QJsonObject tailscale::saved() const {
        QJsonObject object{{u"type"_s, u"tailscale"_s}, {u"tag"_s, name}};
        tailscaleSettings().write(*this, object);
        return object;
    }

    BuildResult tailscale::build() const {
        QJsonObject object{{u"type"_s, u"tailscale"_s}};
        // A profile that is not saved yet has no folder. The core then uses the one that all of them once shared.
        if (profile_id >= 0) object.insert("state_directory"_L1, TailscaleStateFolder(profile_id));
        tailscaleSettings().build(*this, object);
        object.remove("globalDNS"_L1);
        return {object, {}};
    }

    void tailscale::check(Validation::Issues &into) const {
        Server::check(into);
        tailscaleSettings().check(*this, into);
        const auto fail = [&into](const QString &field, const QString &message, const QString &value) {
            into.append({Validation::Severity::Error, field, message, value});
        };
        for (const auto &route : advertise_routes) {
            const auto message = Checks::TailscaleRoute(route);
            if (message.isEmpty()) continue;
            fail(u"advertise_routes"_s, message, route);
            break;
        }
        if (advertise_exit_node && !exit_node.trimmed().isEmpty()) {
            fail(u"exit_node"_s, ValidationText::tr("A node that advertises itself as an exit node cannot use another one; clear the exit node or untick Advertise exit node."), exit_node);
        }
    }

    QString tailscale::typeName() const {
        return u"Tailscale"_s;
    }

    SecurityInfo tailscale::security() const {
        return {.label = QObject::tr("Encrypted"), .transport = u"WireGuard"_s, .level = SecurityLevel::Secure};
    }
} // namespace Configs
