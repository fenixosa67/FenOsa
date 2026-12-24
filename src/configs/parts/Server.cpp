// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Server.h"

#include <QDebug>

#include "include/base/Compatibility.h"
#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/base/Text.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Fragment.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    bool Server::readLink(const Wire::LinkIn &link) {
        if (!link.isReadable()) return false;
        const auto &url = link.url();
        server_port = link.isValid() ? url.port(0) : 0;
        if (url.hasFragment()) name = url.fragment(QUrl::FullyDecoded);
        // In the form that DNS has. The zone of an IPv6 address is escaped only as long as it is in a URL.
        server = url.host(QUrl::FullyEncoded);
        const auto zone = server.indexOf("%25"_L1);
        if (zone > 0 && server.contains(u':')) server = server.first(zone) + u'%' + PercentDecodeLenient(server.sliced(zone + 3));
        dial.readLink(link);
        return true;
    }

    bool Server::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        if (object.contains("tag"_L1)) name = object.value("tag"_L1).toString();
        if (object.contains("server"_L1)) server = toAceHost(object.value("server"_L1).toString());
        if (object.contains("server_port"_L1)) server_port = object.value("server_port"_L1).toInt();
        dial.readSaved(object);
        return true;
    }

    bool Server::readClash(const clash::Entry &entry) {
        name = QString::fromStdString(entry.name);
        server = toAceHost(QString::fromStdString(entry.server));
        server_port = entry.port;
        return true;
    }

    QJsonObject Server::saved() const {
        auto object = dial.saved();
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        if (!server.isEmpty()) object.insert("server"_L1, server);
        if (server_port > 0) object.insert("server_port"_L1, server_port);
        return object;
    }

    QJsonObject Server::identity() const {
        // Without an address there is nothing better to go by than everything.
        if (server.isEmpty()) return saved();
        QJsonObject object{{u"server"_s, server}, {u"server_port"_s, server_port}};
        const auto own = parts();
        if (own.tls) Wire::WritePart(object, u"tls"_s, own.tls->identity());
        if (own.transport) Wire::WritePart(object, u"transport"_s, own.transport->identity());
        if (own.stream) Wire::WritePart(object, u"stream"_s, own.stream->identity());
        return object;
    }

    BuildResult Server::build() const {
        auto object = dial.build().object;
        if (!server.isEmpty()) object.insert("server"_L1, server);
        if (server_port > 0) object.insert("server_port"_L1, server_port);
        if (!isFragmentedByDialer()) return {object, {}};
        if (const auto problem = FragmentSettingsError(); !problem.isEmpty()) {
            qWarning() << "Invalid TLS fragment settings:" << problem;
            return {object, problem};
        }
        // The core does not take the two together.
        object.remove("tcp_fast_open"_L1);
        object.insert("tls_fragment"_L1, DialerFragment());
        return {object, {}};
    }

    bool Server::isFragmentedByDialer() const {
        const auto own = parts();
        if (!IsFragmentingByDialer() || !own.tls || !own.tls->enabled || !own.tls->isFragmenting()) return false;
        const bool isOnQuic = own.transport && own.transport->type == "quic"_L1;
        return traits().dialsTcp && !isOnQuic;
    }

    void Server::checkAddress(Validation::Issues &into) const {
        const auto kind = traits();
        if (!kind.hasAddress) return;
        const auto fail = [&into](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
        };
        const auto host = address().trimmed(), port = portText().trimmed();
        if (!host.isEmpty()) fail(u"server"_s, Validation::Host(host), host);
        else if (kind.needsAddress) fail(u"server"_s, ValidationText::tr("The server address is missing."));
        if (Validation::ToInt(port).value_or(0) != 0) fail(u"server_port"_s, Validation::Port(port), port);
        else if (kind.needsPort) fail(u"server_port"_s, ValidationText::tr("The server port is missing."));
    }

    void Server::check(Validation::Issues &into) const {
        checkAddress(into);
        const auto own = parts();
        const auto *tls = activeTls();
        if (tls) tls->check(into, address().trimmed(), traits().isLimitedTls);
        static const TLS none;
        if (own.transport) own.transport->check(into, tls ? *tls : none);
        if (own.quic) own.quic->check(into);
        if (own.multiplex) own.multiplex->check(into);
        dial.check(into);
        if (own.stream) own.stream->check(into, address().trimmed());
        if (own.xrayMux) own.xrayMux->check(into);
    }

    void Server::moveTo(const QString &address, int port) {
        auto old = this->address().trimmed();
        UnwrapIPV6Host(old);
        if (!old.isEmpty() && !IsIpAddress(old)) keepName(old);
        auto host = address.trimmed();
        UnwrapIPV6Host(host);
        setAddress(host);
        if (port > 0) setPort(port);
    }

    void Server::keepName(const QString &name) {
        const auto own = parts();
        if (own.stream) own.stream->keepName(name);
        if (own.tls && own.tls->server_name.isEmpty()) own.tls->server_name = name;
        if (!own.transport || !own.transport->host.isEmpty()) return;
        const auto &type = own.transport->type;
        // WebSocket and HTTPUpgrade take their host from TLS before they take the address. With REALITY only the latter does.
        const bool isNamedByTls = own.tls && own.tls->enabled && !own.tls->server_name.isEmpty() &&
                                  (type == "httpupgrade"_L1 || (type == "ws"_L1 && !own.tls->isReality()));
        if (!isNamedByTls && (type == "ws"_L1 || type == "httpupgrade"_L1 || type == "http"_L1)) own.transport->host = name;
    }

    const TLS *Server::activeTls() const {
        const auto *tls = parts().tls;
        return tls && (tls->enabled || traits().isAlwaysTls) ? tls : nullptr;
    }

    QString Server::shownAddress() const {
        return ::DisplayAddress(server, server_port);
    }

    QString Server::shownName() const {
        return name.isEmpty() ? shownAddress() : name;
    }

    QString Server::titleWithType() const {
        return QStringLiteral("[%1] %2").arg(typeName(), shownName());
    }

    SecurityInfo Server::security() const {
        const auto own = parts();
        if (own.stream) return SecurityOf(*own.stream);
        const auto *transport = own.transport;
        return SecurityOf(activeTls(), transport ? DisplayTransportName(transport->type) : QString());
    }

    SecurityInfo Server::effectiveSecurity() const {
        auto info = security();
        const auto kind = traits();
        // Naive builds TLS of its own, which does not know the setting.
        const bool isUnderSetting = kind.isOnXray || (parts().tls && !kind.isLimitedTls);
        if (info.caVerified && isUnderSetting && Settings().skip_cert) {
            info.label = QObject::tr("Compromised");
            info.level = SecurityLevel::Weak;
            info.compromised = true;
        }
        return WithPrivateServer(info, address());
    }

    QString Server::jsonLink(bool isNameless) const {
        auto object = saved();
        if (isNameless) object.remove("tag"_L1);
        const QByteArray packed = QJsonObject2QString(object, true).toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        return Fenosa::Compat::link("add"_L1, QLatin1String(packed));
    }
} // namespace Configs
