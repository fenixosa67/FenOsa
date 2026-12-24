// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Transport.h"

#include <QHash>
#include <QJsonArray>

#include <algorithm>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/parts/Tls.h"
#include "include/configs/parts/Wire.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QStringList splitHeaderPairs(const QString &text, const QString &key) {
            if (text.isEmpty()) return {};
            const auto items = text.split(u'|');
            if (items.size() % 2 == 0) return items;
            ParseDiag::Warn(key, ValidationText::tr("The headers must alternate names and values separated by |, for example User-Agent|curl, so they were ignored."));
            return {};
        }

        // The host and the headers are saved in a way that depends on the type, so the profile's side of them is not here.
        const Wire::Table<Transport> &transportSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<Transport> table{u"transport"_s, {
                Setting("host", &Transport::host).onlyInLinks(),
                Setting("path", &Transport::path),
                Setting("method", &Transport::method).trimmed().may(Rules::HttpToken()),
                Setting("headers", &Transport::headers).onlyInLinks().listed(&splitHeaderPairs, [](const QStringList &items) { return items.join(u'|'); }),
                Setting("idle_timeout", &Transport::idle_timeout).trimmed().may(Rules::Duration()),
                Setting("ping_timeout", &Transport::ping_timeout).trimmed().may(Rules::Duration()),
                Setting("max_early_data", &Transport::max_early_data),
                Setting("early_data_header_name", &Transport::early_data_header_name),
                Setting("service_name", &Transport::service_name).inLinks("serviceName"),
                Setting("permit_without_stream", &Transport::permit_without_stream).asDigit(),
            }};
            return table;
        }

        QString text(const std::string &from) {
            return QString::fromStdString(from);
        }

        bool isHost(const QString &header) {
            return header.compare("Host"_L1, Qt::CaseInsensitive) == 0;
        }

        // A header may be saved as one text or as a list of them.
        QString firstText(const QJsonValue &value) {
            if (!value.isArray()) return value.toString();
            const auto items = value.toArray();
            const auto found = std::find_if(items.begin(), items.end(), [](const QJsonValue &item) { return item.isString(); });
            return found == items.end() ? QString() : (*found).toString();
        }
    }

    QString SingBoxTransportType(const QString &type) {
        const auto name = type.trimmed().toLower();
        return name == "websocket"_L1 ? u"ws"_s : name;
    }

    bool AsksForRawHttp(const Wire::LinkIn &link) {
        const auto type = SingBoxTransportType(link.text(u"type"_s));
        return link.text(u"headerType"_s) == "http"_L1 && (type.isEmpty() || type == "tcp"_L1 || type == "raw"_L1);
    }

    void Transport::takeEarlyData() {
        const auto question = path.indexOf(u'?');
        if (!isWebSocketLike() || question < 0) return;

        QStringList others;
        QString length;
        bool isFound = false;
        for (const auto &item : path.mid(question + 1).split(u'&', Qt::SkipEmptyParts)) {
            const auto equals = item.indexOf(u'=');
            const auto name = equals < 0 ? item : item.left(equals);
            if (QUrl::fromPercentEncoding(name.toUtf8()) != "ed"_L1) {
                others << item;
            } else if (!isFound) {
                // Xray looks at the first one and drops them all.
                isFound = true;
                if (equals >= 0) length = QUrl::fromPercentEncoding(item.mid(equals + 1).toUtf8());
            }
        }
        if (length.isEmpty()) return;

        path.truncate(question);
        if (!others.isEmpty()) path += u'?' + others.join(u'&');
        max_early_data = std::max(length.toInt(), 0);
        if (max_early_data > 0) early_data_header_name = u"Sec-WebSocket-Protocol"_s;
    }

    void Transport::readLink(const Wire::LinkIn &link) {
        const bool isRawHttp = AsksForRawHttp(link);
        if (link.has(u"type"_s)) type = SingBoxTransportType(link.text(u"type"_s));
        if (type == "raw"_L1) type = u"tcp"_s;
        if (isRawHttp || type == "h2"_L1) {
            type = u"http"_s;
            method = u"GET"_s;
        }
        transportSettings().read(*this, link);
        // Such a server answers on every path of its list, and the core sends a single one.
        if (isRawHttp) path = path.section(u',', 0, 0, QString::SectionSkipEmpty).trimmed();
        takeEarlyData();
        if (type == "grpc"_L1) ReportGrpcCustomPath(service_name, u"serviceName"_s);
    }

    void Transport::readSaved(const QJsonObject &object) {
        if (object.contains("type"_L1)) type = SingBoxTransportType(object.value("type"_L1).toString());
        transportSettings().read(*this, object);
        if (const auto hosts = object.value("host"_L1); hosts.isArray()) host = JsonStringList(hosts, u"transport.host"_s).join(u',');
        else if (!hosts.isUndefined()) host = hosts.toString();

        auto pairs = object.value("headers"_L1).toObject();
        // For WebSocket the core knows the host only as a header.
        if (type == "ws"_L1) {
            if (const auto name = firstText(pairs.take("Host"_L1)); !name.isEmpty()) host = name;
        }
        if (!pairs.isEmpty()) headers = jsonObjectToQStringList(pairs);
        takeEarlyData();
    }

    void Transport::readClash(const clash::Entry &entry) {
        const auto &ws = entry.ws_opts;
        if (entry.network == "ws" || !ws.path.empty()) {
            type = ws.v2ray_http_upgrade ? u"httpupgrade"_s : u"ws"_s;
            if (!ws.v2ray_http_upgrade) {
                max_early_data = ws.max_early_data;
                early_data_header_name = text(ws.early_data_header_name);
            }
            // Clash uses the server name as the host only when no header says otherwise.
            QString named;
            for (const auto &[name, value] : ws.headers) {
                if (!isHost(text(name))) headers << text(name) << text(value);
                else if (named.isEmpty()) named = text(value);
            }
            host = named.isEmpty() ? text(entry.servername) : named;
            path = text(ws.path);
            takeEarlyData();
        } else if (const auto &service = entry.grpc_opts.grpc_service_name; entry.network == "grpc" || !service.empty()) {
            type = u"grpc"_s;
            // The name that Clash uses by itself; the core would use an empty one.
            service_name = service.empty() ? u"GunService"_s : text(service);
            ReportGrpcCustomPath(service_name, u"grpc-opts.grpc-service-name"_s);
        } else if (const auto &h2 = entry.h2_opts; entry.network == "h2" || !h2.path.empty()) {
            type = u"http"_s;
            if (!h2.host.empty()) host = text(h2.host.front());
            path = text(h2.path);
        } else if (const auto &http = entry.http_opts; entry.network == "http" || !http.method.empty()) {
            type = u"http"_s;
            if (const auto hosts = http.headers.find("Host"); hosts != http.headers.end() && !hosts->second.empty()) host = text(hosts->second.front());
            if (!http.path.empty()) path = text(http.path.front());
            // Clash sends GET when nothing is said, the core would send PUT.
            method = http.method.empty() ? u"GET"_s : text(http.method);
        } else if (!entry.network.empty() && entry.network != "tcp") {
            ParseDiag::Warn(u"network"_s, ValidationText::tr("Unknown network, so no transport is used. Use tcp, ws, http, h2 or grpc."), text(entry.network));
        }
    }

    void Transport::writeLink(QUrlQuery &into, bool isTlsOn) const {
        if (isNone()) return;
        const bool isRawHttp = type == "http"_L1 && !isTlsOn;
        into.addQueryItem(u"type"_s, isRawHttp ? u"tcp"_s : queryText(type));
        if (isRawHttp) into.addQueryItem(u"headerType"_s, u"http"_s);
        transportSettings().write(*this, into);
    }

    QJsonObject Transport::saved() const {
        if (isNone()) return {};
        auto usual = *this;
        usual.takeEarlyData();
        QJsonObject object{{u"type"_s, type}};
        transportSettings().write(usual, object);

        auto pairs = qStringListToJsonObject(headers);
        if (!host.isEmpty()) {
            if (type == "ws"_L1) pairs.insert("Host"_L1, toAceHost(host));
            else if (type == "http"_L1 || type == "httpupgrade"_L1) object.insert("host"_L1, toAceHost(host));
        }
        Wire::WritePart(object, u"headers"_s, pairs);
        return object;
    }

    QJsonObject Transport::identity() const {
        return isNone() ? QJsonObject() : QJsonObject{{u"type"_s, type}};
    }

    BuildResult Transport::build() const {
        // The core refuses a setting that belongs to another type.
        static const QHash<QString, QStringList> known{
            {u"ws"_s, {u"path"_s, u"headers"_s, u"max_early_data"_s, u"early_data_header_name"_s}},
            {u"httpupgrade"_s, {u"host"_s, u"path"_s, u"headers"_s}},
            {u"http"_s, {u"host"_s, u"path"_s, u"method"_s, u"headers"_s, u"idle_timeout"_s, u"ping_timeout"_s}},
            {u"grpc"_s, {u"service_name"_s, u"idle_timeout"_s, u"ping_timeout"_s, u"permit_without_stream"_s}},
            {u"quic"_s, {}},
        };
        auto object = saved();
        if (const auto keys = known.constFind(type); keys != known.constEnd()) {
            for (const auto &key : object.keys()) {
                if (key != "type"_L1 && !keys->contains(key)) object.remove(key);
            }
        }
        // HTTP takes several hosts and picks one of them for each request.
        if (const auto hosts = object.value("host"_L1).toString(); type == "http"_L1 && hosts.contains(u',')) {
            QJsonArray list;
            for (const auto &item : hosts.split(u',', Qt::SkipEmptyParts)) list << item.trimmed();
            object.insert("host"_L1, list);
        }
        return {object, {}};
    }

    void Transport::check(Validation::Issues &into, const TLS &tls) const {
        using Validation::Severity;
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
        };
        static const QStringList types{u"tcp"_s, u"ws"_s, u"httpupgrade"_s, u"http"_s, u"grpc"_s, u"quic"_s};
        const auto name = type.trimmed();
        if (!name.isEmpty() && !types.contains(name)) {
            report(Severity::Error, u"transport.type"_s, ValidationText::tr("sing-box does not support the transport \"%1\". Use ws, httpupgrade, http, grpc or quic.").arg(name), type);
        }

        const bool isHttp = type == "http"_L1;
        if (isHttp || isWebSocketLike()) report(Severity::Warning, u"transport.host"_s, Checks::HostHeader(host, isHttp), host);
        if (isHttp) report(Severity::Warning, u"transport.method"_s, Validation::HttpToken(method), method);
        if (isHttp || type == "grpc"_L1) {
            report(Severity::Error, u"transport.idle_timeout"_s, Validation::Duration(idle_timeout), idle_timeout);
            report(Severity::Error, u"transport.ping_timeout"_s, Validation::Duration(ping_timeout), ping_timeout);
        }
        if (type != "quic"_L1) return;
        if (!tls.enabled) {
            report(Severity::Error, u"transport.type"_s, ValidationText::tr("The QUIC transport needs TLS. Set Security to tls."));
        } else if (tls.isReality()) {
            report(Severity::Error, u"transport.type"_s, ValidationText::tr("Reality does not work with the QUIC transport. Clear the Reality key, or choose another transport."));
        } else if (tls.hasOwnFingerprint()) {
            report(Severity::Warning, u"tls.utls.fingerprint"_s, ValidationText::tr("uTLS is not used with the QUIC transport."));
        }
    }

    QJsonObject TlsForTransport(QJsonObject tls, const QString &transportType) {
        // QUIC has its own TLS, which cannot imitate a browser. REALITY would not work without it, and is refused by the check.
        if (transportType == "quic"_L1 && !tls.contains("reality"_L1)) tls.remove("utls"_L1);
        return tls;
    }

    QJsonObject TransportForTls(QJsonObject transport, const QJsonObject &tls) {
        const auto serverName = tls.value("server_name"_L1).toString();
        // The name that REALITY hides behind belongs to someone else's site and is no host of the server.
        const bool isPlainTls = tls.value("enabled"_L1).toBool() && !tls.contains("reality"_L1);
        if (transport.value("type"_L1).toString() != "ws"_L1 || !isPlainTls || serverName.isEmpty()) return transport;

        // Without a host the core names the address of the server, while Xray names the one from TLS.
        auto headers = transport.value("headers"_L1).toObject();
        const auto names = headers.keys();
        if (std::any_of(names.begin(), names.end(), &isHost)) return transport;
        headers.insert("Host"_L1, serverName);
        transport.insert("headers"_L1, headers);
        return transport;
    }

    void ReportGrpcCustomPath(const QString &serviceName, const QString &field) {
        if (!serviceName.startsWith(u'/')) return;
        ParseDiag::Warn(field, ValidationText::tr("sing-box cannot dial a custom gRPC path (a service name starting with /), so the connection will fail."), serviceName);
    }

    QString ImportOutboundNetwork(const QJsonValue &value) {
        QStringList written{value.toString()};
        if (value.isArray()) {
            written.clear();
            for (const auto &item : value.toArray()) written << item.toString();
        }
        const auto names = Validation::Items(written.join(u',').toLower(), Validation::Split::Comma);
        const bool hasTcp = names.contains("tcp"_L1), hasUdp = names.contains("udp"_L1);
        if (names.count("tcp"_L1) + names.count("udp"_L1) < names.size()) {
            ParseDiag::Warn(u"network"_s, ValidationText::tr("Unknown network, so both TCP and UDP are used. Use tcp or udp."), names.join(u','));
            return {};
        }
        return hasTcp == hasUdp ? QString() : hasTcp ? u"tcp"_s : u"udp"_s;
    }
} // namespace Configs
