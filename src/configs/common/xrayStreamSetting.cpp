// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/xrayStreamSetting.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

#include "include/base/Base.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/database/DatabaseManager.h"
#include "include/database/entities/RouteDns.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        namespace Wire = Wire;

        // --- The settings that are in use. Each is an object under a key of its own. ---

        template <typename Stream, typename Work>
        void withXrayTransport(Stream &stream, Work &&work) {
            const auto &network = stream.network;
            if (network == "xhttp"_L1) work("xhttpSettings"_L1, stream.xhttp);
            else if (network == "ws"_L1) work("wsSettings"_L1, stream.ws);
            else if (network == "httpupgrade"_L1) work("httpupgradeSettings"_L1, stream.httpupgrade);
            else if (network == "grpc"_L1) work("grpcSettings"_L1, stream.grpc);
            else if (network == "kcp"_L1) work("kcpSettings"_L1, stream.kcp);
            else if (network == "xdrive"_L1) work("xdriveSettings"_L1, stream.xdrive);
        }

        template <typename Stream, typename Work>
        void withXraySecurity(Stream &stream, Work &&work) {
            if (stream.security == "tls"_L1) work("tlsSettings"_L1, stream.TLS);
            else if (stream.security == "reality"_L1) work("realitySettings"_L1, stream.reality);
        }

        // --- Plain TCP that looks like HTTP/1.1 ---

        QJsonObject httpDisguiseFromLink(const Wire::LinkIn &link) {
            const auto list = [&link](const QString &key) { return SplitAndTrim(link.text(key), u","_s, false); };
            const auto paths = list(u"path"_s);
            QJsonArray hosts;
            for (const auto &host : list(u"host"_s)) hosts << toAceHost(host);

            QJsonObject request, header{{u"type"_s, u"http"_s}};
            if (!paths.isEmpty()) request.insert("path"_L1, QJsonArray::fromStringList(paths));
            if (!hosts.isEmpty()) request.insert("headers"_L1, QJsonObject{{u"Host"_s, hosts}});
            if (!request.isEmpty()) header.insert("request"_L1, request);
            return {{u"header"_s, header}};
        }

        void httpDisguiseToLink(const QJsonObject &rawSettings, QUrlQuery &into) {
            const auto header = rawSettings["header"_L1].toObject(), request = header["request"_L1].toObject();
            if (header["type"_L1].toString() != "http"_L1) return;
            into.addQueryItem(u"headerType"_s, u"http"_s);
            for (const auto &[key, list] : {std::pair{u"path"_s, request["path"_L1]}, std::pair{u"host"_s, request["headers"_L1]["Host"_L1]}}) {
                if (const auto items = list.toArray(); !items.isEmpty()) into.addQueryItem(key, queryText(QJsonArray2QListString(items).join(u',')));
            }
        }

        QString xraySecurityProblem(const QString &security) {
            const auto usual = security.trimmed();
            if (QStringList{u""_s, u"none"_s, u"tls"_s, u"reality"_s}.contains(usual.toLower())) return {};
            return ValidationText::tr("Xray does not support the security \"%1\". Use none, tls or reality.").arg(usual);
        }
    }

    QString NormalizeXrayNetwork(const QString &network) {
        static const QHash<QString, QString> others{{u"tcp"_s, u"raw"_s}, {u"splithttp"_s, u"xhttp"_s}, {u"websocket"_s, u"ws"_s}, {u"mkcp"_s, u"kcp"_s}};
        const auto name = network.toLower();
        return others.value(name, name);
    }

    QString getDirectDomainStrategy() {
        const auto &settings = *dataManager->settingsRepo;
        bool isFromRoute = false;
        const auto dns = RouteDns::Current(&isFromRoute);
        // A DNS object written by the user decides for itself, unless the route profile brings its own DNS.
        const bool isLimited = dns.direct_dns_disable_ipv6 && (isFromRoute || !settings.use_dns_object);
        return isLimited ? u"ipv4_only"_s : settings.default_domain_strategy;
    }

    QString getXrayOutboundDomainStrategy() {
        static const QHash<QString, QString> names{
            {u"prefer_ipv4"_s, u"UseIPv4v6"_s}, {u"prefer_ipv6"_s, u"UseIPv6v4"_s}, {u"ipv4_only"_s, u"ForceIPv4"_s}, {u"ipv6_only"_s, u"ForceIPv6"_s},
        };
        const auto strategy = getDirectDomainStrategy();
        // Without IPv6 for the DNS only, a name that does not resolve here may still be tried.
        const bool isOnlyLimited = strategy == "ipv4_only"_L1 && dataManager->settingsRepo->default_domain_strategy != strategy;
        return isOnlyLimited ? u"UseIPv4"_s : names.value(strategy, u"UseIP"_s);
    }

    bool xrayStreamSetting::IsXdns() const {
        return NormalizeXrayNetwork(network) == "kcp"_L1 && XrayFinalmaskHasXdns(finalmask);
    }

    // --- Links ---

    void xrayStreamSetting::readMasks(const Wire::LinkIn &link) {
        const auto key = link.has(u"fm"_s) ? u"fm"_s : u"finalmask"_s;
        if (!link.has(key)) return;
        QJsonParseError problem;
        QJsonDocument document;
        // Most of it is base64 and hex, where a plus is a plus.
        for (const auto &text : queryValueDecodings(link.query(), key, false)) {
            document = QJsonDocument::fromJson(text.toUtf8(), &problem);
            if (problem.error == QJsonParseError::NoError) break;
        }
        if (problem.error != QJsonParseError::NoError) {
            ParseDiag::Warn(key, ValidationText::tr("The finalmask value is not valid JSON (%1), so it was ignored.").arg(problem.errorString()));
        } else if (!document.isObject()) {
            ParseDiag::Warn(key, ValidationText::tr("The finalmask value must be a JSON object, so it was ignored."));
        } else {
            finalmask = document.object();
            UpgradeXrayFinalmask(finalmask);
        }
    }

    bool xrayStreamSetting::readLink(const Wire::LinkIn &link) {
        readMasks(link);
        if (const auto type = link.text(u"type"_s).trimmed(); !type.isEmpty()) network = NormalizeXrayNetwork(type);
        auto problem = Checks::XrayNetwork(network);
        if (network == "xdrive"_L1) problem = ValidationText::tr("XDRIVE has no share-link format. Import the server's JSON configuration instead.");
        if (!problem.isEmpty()) {
            ParseDiag::Error(u"type"_s, problem, network);
            return false;
        }

        const auto disguise = link.text(u"headerType"_s);
        if (network == "raw"_L1 && disguise == "http"_L1) rawSettings = httpDisguiseFromLink(link);
        if (link.has(u"security"_s)) security = link.text(u"security"_s).trimmed().toLower();
        withXraySecurity(*this, [&link](auto, auto &part) { part.readLink(link); });
        withXrayTransport(*this, [&link](auto, auto &part) {
            if constexpr (requires { part.readLink(link); }) part.readLink(link);
        });
        if (network == "kcp"_L1) AddXrayKcpMasks(finalmask, u"headerType"_s, disguise, {}, link.text(u"seed"_s));
        return true;
    }

    void xrayStreamSetting::writeLink(QUrlQuery &into) const {
        if (!network.isEmpty()) into.addQueryItem(u"type"_s, network == "raw"_L1 ? u"tcp"_s : queryText(network));
        if (const auto masks = SharedXrayFinalmask(finalmask); !masks.isEmpty()) into.addQueryItem(u"fm"_s, queryLiteral(QJsonObject2QString(masks, true)));
        if (network == "raw"_L1) httpDisguiseToLink(rawSettings, into);
        if (!security.isEmpty()) into.addQueryItem(u"security"_s, queryText(security));
        const auto write = [&into](auto, const auto &part) {
            if constexpr (requires { part.writeLink(into); }) part.writeLink(into);
        };
        withXraySecurity(*this, write);
        withXrayTransport(*this, write);
    }

    // --- JSON ---

    void xrayStreamSetting::readResolvers(const QJsonObject &object) {
        if (const auto value = object["xdnsResolvers"_L1]; !value.isUndefined()) {
            QStringList lines;
            for (const auto &item : value.isArray() ? value.toArray() : QJsonArray{value}) {
                if (item.isString()) lines << item.toString();
                else if (!item.isNull()) ParseDiag::Warn(u"xdnsResolvers"_s, ValidationText::tr("List items that are not text were ignored."));
            }
            xdnsResolvers.lines = ImportResolverLines(lines, ResolverFlavor::Xdns, u"xdnsResolvers"_s);
        }
        const auto list = object["xdnsResolverList"_L1];
        if (list.isUndefined()) return;
        if (!ParseDiag::Active()) xdnsResolvers.ipListId = list.toInt(-1);
        else ParseDiag::Warn(u"xdnsResolverList"_s, ValidationText::tr("The resolver IP list belongs to another installation, so it was not imported."));
    }

    bool xrayStreamSetting::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        const auto either = [&object](QLatin1StringView name, QLatin1StringView oldName) {
            const auto value = object[name];
            return value.isObject() ? value.toObject() : object[oldName].toObject();
        };

        if (object["finalmask"_L1].isObject()) finalmask = object["finalmask"_L1].toObject();
        if (ParseDiag::Active()) UpgradeXrayFinalmask(finalmask);
        if (object["sockopt"_L1].isObject()) {
            sockopt = object["sockopt"_L1].toObject();
            for (const auto &key : {u"dialerProxy"_s, u"domainStrategy"_s}) RemoveXrayKeys(sockopt, key);
        }

        // Xray calls the network a method now.
        for (const auto key : {"network"_L1, "method"_L1}) {
            if (object.contains(key)) network = object[key].toString();
        }
        network = NormalizeXrayNetwork(network);
        if (!XrayNetworks.contains(network)) return false;
        if (network == "raw"_L1) rawSettings = either("rawSettings"_L1, "tcpSettings"_L1);
        if (object.contains("security"_L1)) security = object["security"_L1].toString().trimmed().toLower();
        withXraySecurity(*this, [&object](QLatin1StringView key, auto &part) { part.readSaved(object[key].toObject()); });
        withXrayTransport(*this, [&either](QLatin1StringView key, auto &part) {
            part.readSaved(either(key, key == "xhttpSettings"_L1 ? "splithttpSettings"_L1 : key));
        });

        if (network == "kcp"_L1 && ParseDiag::Active()) {
            const auto settings = object["kcpSettings"_L1].toObject();
            const auto header = settings["header"_L1];
            AddXrayKcpMasks(finalmask, u"kcpSettings.header.type"_s, header["type"_L1].toString(), header["domain"_L1].toString(),
                            settings["seed"_L1].toString());
        }
        if (network == "xdrive"_L1) {
            if (object.contains("address"_L1)) xdrive.frontAddress = object["address"_L1].toString();
            if (object.contains("port"_L1)) xdrive.frontPort = object["port"_L1].toInt();
        }
        readResolvers(object);
        return true;
    }

    QJsonObject xrayStreamSetting::saved() const {
        QJsonObject object{{u"network"_s, network}, {u"security"_s, security}};
        Wire::WritePart(object, u"finalmask"_s, finalmask);
        Wire::WritePart(object, u"sockopt"_s, sockopt);
        if (network == "raw"_L1) Wire::WritePart(object, u"rawSettings"_s, rawSettings);
        // Even an empty object says which settings are meant.
        const auto write = [&object](QLatin1StringView key, const auto &part) { object.insert(key, part.saved()); };
        withXraySecurity(*this, write);
        withXrayTransport(*this, write);
        if (network == "xdrive"_L1) {
            if (!xdrive.frontAddress.isEmpty()) object.insert("address"_L1, toAceHost(xdrive.frontAddress));
            if (xdrive.frontPort > 0) object.insert("port"_L1, xdrive.frontPort);
        }
        if (IsXdns()) {
            if (!xdnsResolvers.lines.isEmpty()) object.insert("xdnsResolvers"_L1, QListStr2QJsonArray(xdnsResolvers.lines));
            if (xdnsResolvers.ipListId >= 0) object.insert("xdnsResolverList"_L1, xdnsResolvers.ipListId);
        }
        return object;
    }

    QJsonObject xrayStreamSetting::identity() const {
        // Not the path or the host of a disguise: subscriptions change them all the time.
        QJsonObject object{{u"network"_s, network}, {u"security"_s, security}};
        withXraySecurity(*this, [&object](auto, const auto &part) {
            if (!part.serverName.isEmpty()) object.insert("sni"_L1, toAceHost(part.serverName));
            if (!part.fingerprint.isEmpty()) object.insert("fingerprint"_L1, part.fingerprint);
        });
        // The keys of ECH change, a server to ask for them does not.
        if (const auto &ech = TLS.echConfigList; security == "tls"_L1 && !ech.isEmpty()) object.insert("ech"_L1, ech.contains("://"_L1) ? ech : u"static"_s);
        if (network == "xdrive"_L1) xdrive.addIdentity(object);
        if (IsXdns()) {
            QStringList names;
            for (const auto &name : XrayXdnsNames(finalmask)) names << XrayLower(name);
            names.sort();
            names.removeDuplicates();
            object.insert("xdns"_L1, QJsonArray::fromStringList(names));
        }
        return object;
    }

    BuildResult xrayStreamSetting::build(const QString &owner) const {
        auto object = saved();
        object.remove("xdnsResolvers"_L1);
        object.remove("xdnsResolverList"_L1);
        withXraySecurity(*this, [&object](QLatin1StringView key, const auto &part) { object.insert(key, part.build()); });
        if (!IsXdns() || xdnsResolvers.IsEmpty()) return {object, {}};

        const auto addresses = BuildResolvers(xdnsResolvers, ResolverFlavor::Xdns, owner);
        if (!addresses.error.isEmpty()) return {{}, addresses.error};
        if (!addresses.resolvers.isEmpty()) {
            auto masks = finalmask;
            SetXrayXdnsResolvers(masks, addresses.resolvers);
            object.insert("finalmask"_L1, masks);
        }
        return {object, {}};
    }

    // --- The rest ---

    bool xrayStreamSetting::readClash(const clash::Entry &entry) {
        if (!entry.network.empty()) network = QString::fromStdString(entry.network);
        if (network == "tcp"_L1) network = u"raw"_s;
        if (!QStringList{u"raw"_s, u"ws"_s, u"grpc"_s, u"xhttp"_s}.contains(network)) return false;
        if (network == "ws"_L1 && entry.ws_opts.v2ray_http_upgrade) network = u"httpupgrade"_s;
        if (entry.tls) security = entry.reality_opts.public_key.empty() ? u"tls"_s : u"reality"_s;
        const auto read = [&entry](auto, auto &part) {
            if constexpr (requires { part.readClash(entry); }) part.readClash(entry);
        };
        withXraySecurity(*this, read);
        withXrayTransport(*this, read);
        return true;
    }

    void xrayStreamSetting::keepName(const QString &name) {
        const auto keep = [&name](QString &field) {
            if (field.isEmpty()) field = name;
        };
        withXraySecurity(*this, [&keep](auto, auto &part) { keep(part.serverName); });
        // They take the name of TLS before the address, XHTTP that of REALITY as well.
        if (security == "tls"_L1) return;
        if (network == "ws"_L1) keep(ws.host);
        if (network == "httpupgrade"_L1) keep(httpupgrade.host);
        if (network == "xhttp"_L1 && security != "reality"_L1) keep(xhttp.host);
    }

    void xrayStreamSetting::check(Validation::Issues &into, const QString &serverAddress) const {
        const XrayReport report(into, u"streamSettings."_s);
        report.error(u"network"_s, Checks::XrayNetwork(network), network);
        report.error(u"security"_s, xraySecurityProblem(security), security);
        report.error(u"security"_s, Checks::XrayRealityNetwork(security, network));
        const auto protection = security.trimmed().toLower();
        if (protection == "tls"_L1) TLS.check(report.within(u"tlsSettings"_s), serverAddress);
        if (protection == "reality"_L1) reality.check(report.within(u"realitySettings"_s));

        const bool hasOwnResolvers = IsXdns() && !xdnsResolvers.IsEmpty();
        Checks::XrayFinalmask(into, u"streamSettings.finalmask."_s, finalmask, hasOwnResolvers);
        if (hasOwnResolvers) {
            for (const auto &line : xdnsResolvers.lines) {
                const auto problem = Checks::XdnsResolverLine(line);
                report.error(u"xdnsResolvers"_s, problem, line.trimmed());
                if (!problem.isEmpty()) break;
            }
        }

        const auto transport = NormalizeXrayNetwork(network);
        if (transport == "httpupgrade"_L1) httpupgrade.check(report.within(u"httpupgradeSettings"_s));
        if (transport == "kcp"_L1) kcp.check(report.within(u"kcpSettings"_s));
        if (transport == "xdrive"_L1) xdrive.check(report.within(u"xdriveSettings"_s), report);
        if (transport != "xhttp"_L1) return;
        report.error(u"finalmask.quicParams.congestion"_s, Checks::XrayCongestion(XrayPointer(finalmask, u"quicParams"_s).toObject()));
        xhttp.check(report.within(u"xhttpSettings"_s));
        const QJsonObject stream{{u"network"_s, u"xhttp"_s}, {u"xhttpSettings"_s, xhttp.saved()}};
        Checks::XrayXHTTPDownloadLeg(into, {}, QJsonObject{{u"streamSettings"_s, stream}});
    }

    namespace Checks {
        QString XrayNetwork(const QString &network) {
            const auto usual = network.trimmed();
            if (usual.isEmpty() || XrayNetworks.contains(NormalizeXrayNetwork(usual))) return {};
            return ValidationText::tr("FenOsa does not support the Xray transport \"%1\". Use raw, xhttp, ws, httpupgrade, grpc, kcp or xdrive.").arg(usual);
        }

        QString XrayRealityNetwork(const QString &security, const QString &network) {
            const auto usual = NormalizeXrayNetwork(network.trimmed());
            const bool isUsable = usual.isEmpty() || usual == "raw"_L1 || usual == "xhttp"_L1 || usual == "grpc"_L1;
            if (isUsable || security.trimmed().toLower() != "reality"_L1) return {};
            return ValidationText::tr("REALITY works only with the raw, xhttp or grpc transport.");
        }
    }
}
