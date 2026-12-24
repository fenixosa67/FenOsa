// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/xrayVless.h"

#include "include/base/Json.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/ForeignConfig.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The plain texts in "settings".
        const QList<QPair<QString, QString xrayVless::*>> xrayVlessTexts{
            {u"address"_s, &xrayVless::server},
            {u"id"_s, &xrayVless::uuid},
            {u"encryption"_s, &xrayVless::encryption},
            {u"flow"_s, &xrayVless::flow},
        };
    }

    // How the stream goes, under the name that Xray has for it now.
    QString xrayVless::carrier() const {
        return NormalizeXrayNetwork(streamSetting.network);
    }

    // Xray knows flows and "none" in one spelling only, and wants "none" where links have nothing.
    void xrayVless::tidyAccount() {
        flow = flow.trimmed().toLower();
        encryption = encryption.trimmed();
        if (encryption.isEmpty() || encryption.compare("none"_L1, Qt::CaseInsensitive) == 0) encryption = u"none"_s;
    }

    // Without a flow the server may still answer. With one that does not fit, nothing gets through.
    void xrayVless::dropUselessFlow() {
        if (!AcceptOptional(u"flow"_s, flowProblem(), flow)) flow.clear();
    }

    bool xrayVless::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        uuid = from.url().userName();
        encryption = from.text(u"encryption"_s);
        flow = from.text(u"flow"_s);
        tidyAccount();
        if (!streamSetting.readLink(from)) return false;
        multiplex.readLink(from);
        dropUselessFlow();
        return !uuid.isEmpty() && !server.isEmpty();
    }

    bool xrayVless::readSaved(const QJsonObject &object) {
        if (object.value("protocol"_L1).toString() != "vless"_L1) return false;
        if (object.contains("tag"_L1)) name = object.value("tag"_L1).toString();
        const auto settings = object.value("settings"_L1).toObject();
        for (const auto &[key, field] : xrayVlessTexts) {
            if (settings.contains(key)) this->*field = settings.value(key).toString();
        }
        if (settings.contains("port"_L1)) server_port = settings.value("port"_L1).toInt();

        const auto stream = object.value("streamSettings"_L1).toObject();
        const bool isWhole = stream.isEmpty() || streamSetting.readSaved(stream);
        // Taken out of there: the interface has a field of its own, and clearing that must be enough.
        const auto interface = streamSetting.sockopt.take("interface"_L1).toString();
        if (!interface.isEmpty()) dial.bind_interface = interface;

        // The program keeps Mux where Xray once had it. A configuration from elsewhere has it among the settings.
        Wire::ReadPart(object, u"mux"_s, multiplex);
        if (settings.value("multiplex"_L1).isObject()) multiplex.readMultiplex(settings.value("multiplex"_L1).toObject());
        if (ParseDiag::Active()) {
            tidyAccount();
            dropUselessFlow();
        }
        return isWhole;
    }

    bool xrayVless::readClash(const clash::Entry &entry) {
        if (entry.type != "vless" || clash::ReportTlsWrapper(entry, "VLESS")) return false;
        Server::readClash(entry);
        uuid = QString::fromStdString(entry.uuid);
        flow = QString::fromStdString(entry.flow);
        encryption = QString::fromStdString(entry.encryption);
        tidyAccount();
        streamSetting.readClash(entry);
        multiplex.readClash(entry);
        dropUselessFlow();
        return true;
    }

    QString xrayVless::link() const {
        // There is no way to write the account of the storage into it.
        if (carrier() == "xdrive"_L1) return {};
        QUrlQuery query;
        query.addQueryItem(u"encryption"_s, queryText(encryption));
        if (!flow.isEmpty()) query.addQueryItem(u"flow"_s, queryText(flow));
        streamSetting.writeLink(query);
        multiplex.writeLink(query);
        // Xray has no use for the other dial settings.
        if (!dial.bind_interface.isEmpty()) query.addQueryItem(u"bind_interface"_s, queryText(dial.bind_interface));

        QUrl url;
        url.setScheme(u"vless"_s);
        url.setUserName(uuid);
        url.setHost(server);
        url.setPort(server_port);
        // Many programs read a plus as a space.
        url.setQuery(query.toString(QUrl::FullyEncoded).replace(u'+', "%2B"_L1), QUrl::TolerantMode);
        if (!name.isEmpty()) url.setFragment(name, QUrl::DecodedMode);
        return url.toString(QUrl::FullyEncoded);
    }

    QJsonObject xrayVless::settings() const {
        QJsonObject object{{u"port"_s, server_port}};
        for (const auto &[key, field] : xrayVlessTexts) object.insert(key, this->*field);
        if (flow.isEmpty() || flow == "none"_L1) object.remove("flow"_L1);
        return object;
    }

    // Xray has it among the options of the socket.
    QJsonObject xrayVless::withInterface(QJsonObject stream) const {
        if (dial.bind_interface.isEmpty()) return stream;
        auto sockopt = stream.value("sockopt"_L1).toObject();
        sockopt.insert("interface"_L1, dial.bind_interface);
        stream.insert("sockopt"_L1, sockopt);
        return stream;
    }

    QJsonObject xrayVless::saved() const {
        QJsonObject object{{u"protocol"_s, u"vless"_s}, {u"settings"_s, settings()}};
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        Wire::WritePart(object, u"streamSettings"_s, withInterface(streamSetting.saved()));
        Wire::WritePart(object, u"mux"_s, multiplex.saved());
        return object;
    }

    BuildResult xrayVless::build() const {
        return {{{u"type"_s, u"socks"_s}, {u"server"_s, u"127.0.0.1"_s}}, {}};
    }

    bool xrayVless::isMuxOnByDefault() const {
        // XDRIVE is never without it. Every connection of XDNS would open sockets of its own to all resolvers.
        if (carrier() == "xdrive"_L1 || streamSetting.IsXdns()) return true;
        // XHTTP shares connections by itself, and most servers refuse a second layer of it.
        return carrier() != "xhttp"_L1 && Settings().xray_mux_default_on;
    }

    BuildResult xrayVless::buildXray() const {
        const auto stream = streamSetting.build(u"[%1] %2"_s.arg(typeName(), shownName()));
        if (!stream.error.isEmpty()) return {{}, stream.error};
        auto settings = this->settings();
        auto mux = multiplex.build(isMuxOnByDefault());
        // With XDRIVE nothing can go beside Mux, so Xray refuses to be told to.
        if (carrier() == "xdrive"_L1 && mux.value("xudpProxyUDP443"_L1) == "skip"_L1) mux.remove("xudpProxyUDP443"_L1);
        Wire::WritePart(settings, u"multiplex"_s, mux);

        QJsonObject object{{u"protocol"_s, u"vless"_s}, {u"settings"_s, settings}};
        Wire::WritePart(object, u"streamSettings"_s, withInterface(stream.object));
        // Not saved with it: there the interface would stay after the user has cleared it.
        BindXrayDownloadLeg(object, dial.bind_interface);
        return {object, {}};
    }

    QString xrayVless::typeName() const {
        return u"VLESS (Xray)"_s;
    }

    SecurityInfo xrayVless::security() const {
        auto info = SecurityOf(streamSetting);
        const auto &tls = streamSetting.TLS;
        if (streamSetting.security == "tls"_L1 && !XrayTlsPinsPeer(tls.pinnedPeerCertSha256, tls.verifyPeerCertByName)) {
            info.caVerified = !tls.allowInsecure;
            if (tls.allowInsecure) {
                info.label = QObject::tr("Insecure TLS");
                info.level = SecurityLevel::Weak;
            }
        }
        if (IsVlessEncrypted(encryption)) {
            // It covers both directions and proves who the server is, whatever is around it.
            if (info.isDangerous()) {
                info.label = QObject::tr("Encrypted");
                info.level = SecurityLevel::Secure;
            }
            info.caVerified = false;
            return info;
        }
        if (carrier() != "xhttp"_L1) return info;
        const QJsonObject stream{{u"network"_s, u"xhttp"_s}, {u"xhttpSettings"_s, streamSetting.xhttp.saved()}};
        return WithXrayDownloadLeg(info, address(), XrayDownloadLeg({{u"streamSettings"_s, stream}}));
    }

    // The settings of the download leg were kept as they came.
    void xrayVless::dropForeign(Validation::Issues &into) {
        auto &xhttp = streamSetting.xhttp;
        auto leg = QString2QJsonObject(xhttp.downloadSettings);
        const bool hadKeyLog = StripXrayStreamKeyLog(leg, u"streamSettings.xhttpSettings.extra.downloadSettings."_s, into);
        if (StripXrayDialerState(leg) || hadKeyLog) xhttp.downloadSettings = QJsonObject2QString(leg, true);
        StripXrayFinalmaskKeyLog(streamSetting.finalmask, u"streamSettings.finalmask."_s, into);
    }

    QString xrayVless::flowProblem() const {
        static const QStringList flows{QString(), u"none"_s, u"xtls-rprx-vision"_s, u"xtls-rprx-vision-udp443"_s};
        if (const auto problem = Validation::OneOf(flow, flows); !problem.isEmpty()) return problem;
        const auto &security = streamSetting.security;
        const bool isOnTls = (carrier().isEmpty() || carrier() == "raw"_L1) && (security == "tls"_L1 || security == "reality"_L1);
        if (flow.startsWith("xtls-rprx-vision"_L1) && !isOnTls && !IsVlessEncrypted(encryption)) {
            return ValidationText::tr("XTLS Vision needs the raw network with TLS or REALITY, or VLESS encryption: change the network or security, or clear the flow.");
        }
        const bool isNone = flow.trimmed().isEmpty() || flow.trimmed() == "none"_L1;
        if (carrier() != "xdrive"_L1 || isNone) return {};
        return ValidationText::tr("XDRIVE does not support a flow; clear it.");
    }

    void xrayVless::check(Validation::Issues &into) const {
        Server::check(into);
        const XrayReport report(into, {});
        report.error(u"id"_s, Validation::XrayId(uuid));
        report.error(u"encryption"_s, Checks::XrayVlessEncryption(encryption));
        report.error(u"flow"_s, flowProblem(), flow);
        if (carrier() != "xdrive"_L1) return;
        if (!IsVlessEncrypted(encryption.trimmed())) {
            report.error(u"encryption"_s, ValidationText::tr("XDRIVE needs VLESS encryption: enter the mlkem768x25519plus string the server gives."));
        }
        if (multiplex.isOff()) report.warning(u"mux"_s, ValidationText::tr("Xray always multiplexes XDRIVE, so Off has no effect."));
    }
} // namespace Configs
