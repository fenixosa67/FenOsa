// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/custom.h"

#include <QJsonArray>

#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/configs/outbounds/ForeignConfig.h"
#include "include/configs/outbounds/RawOutbound.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Many programs allow them in their JSON, so it is worth a word that this is what is wrong.
        bool hasJsonComment(const QString &text) {
            bool isInText = false;
            for (qsizetype i = 0; i < text.size(); ++i) {
                if (isInText && text.at(i) == u'\\') ++i;
                else if (text.at(i) == u'"') isInText = !isInText;
                else if (!isInText && (text.sliced(i).startsWith("//"_L1) || text.sliced(i).startsWith("/*"_L1))) return true;
            }
            return false;
        }

        QJsonValue anySpelling(const QJsonObject &object, const QString &name) {
            const auto keys = XrayKeys(object, name);
            return keys.isEmpty() ? QJsonValue(QJsonValue::Undefined) : object.value(keys.first());
        }
    }

    bool Custom::isForXray() const {
        return type == QLatin1String(CustomXrayOutbound) || type == QLatin1String(CustomXrayFullConfig);
    }

    bool Custom::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        if (object.contains("name"_L1)) name = object.value("name"_L1).toString();
        if (object.contains("subtype"_L1)) type = object.value("subtype"_L1).toString().trimmed();
        if (object.contains("config"_L1)) config = object.value("config"_L1).toString();
        return true;
    }

    QJsonObject Custom::saved() const {
        return {{u"type"_s, u"custom"_s}, {u"name"_s, name}, {u"subtype"_s, type}, {u"config"_s, config}};
    }

    QJsonObject Custom::egress() const {
        const auto root = QString2QJsonObject(config);
        if (type == QLatin1String(CustomFullConfig)) return SingBoxEgress(root);
        if (type == QLatin1String(CustomXrayFullConfig)) return XrayEgress(root);
        return isForXray() || type == QLatin1String(CustomOutbound) ? root : QJsonObject();
    }

    QJsonObject Custom::identity() const {
        const auto server = isForXray() ? XrayIdentity(egress()) : SingBoxIdentity(egress());
        return server.isEmpty() ? saved() : QJsonObject{{u"subtype"_s, type}, {u"ob"_s, server}};
    }

    SecurityInfo Custom::security() const {
        return isForXray() ? XraySecurity(egress()) : SingBoxSecurity(egress());
    }

    BuildResult Custom::build() const {
        // sing-box gets a stand-in for the outbound of Xray.
        if (type == QLatin1String(CustomXrayOutbound)) return {{{u"type"_s, u"socks"_s}, {u"server"_s, u"127.0.0.1"_s}}, {}};
        return {QString2QJsonObject(config), {}};
    }

    BuildResult Custom::buildXray() const {
        if (type != QLatin1String(CustomXrayOutbound)) return {};
        auto outbound = QString2QJsonObject(config);
        UpgradeXrayOutbound(outbound);
        return {outbound, {}};
    }

    ServerTraits Custom::traits() const {
        // sing-box has these among its endpoints only.
        static const QStringList endpoints{
            u"wireguard"_s, u"tailscale"_s, u"masque"_s, u"masque-client"_s, u"masque-server"_s,
            u"openvpn-client"_s, u"openvpn-server"_s, u"openconnect"_s, u"ikev2-client"_s, u"ikev2-server"_s,
        };
        const bool isEndpoint = type == QLatin1String(CustomOutbound) && endpoints.contains(egress().value("type"_L1).toString());
        return {
            .isOnXray = type == QLatin1String(CustomXrayOutbound),
            .isWholeXrayConfig = type == QLatin1String(CustomXrayFullConfig),
            .isEndpoint = isEndpoint,
            .hasAddress = false,
        };
    }

    QString Custom::typeName() const {
        if (type == QLatin1String(CustomFullConfig)) return u"Custom Config"_s;
        if (type == QLatin1String(CustomXrayFullConfig)) return u"Custom Xray Config"_s;
        if (type != QLatin1String(CustomOutbound) && !isForXray()) return type;
        auto protocol = egress().value(isForXray() ? "protocol"_L1 : "type"_L1).toString();
        if (!protocol.isEmpty()) protocol[0] = protocol[0].toUpper();
        QStringList words{u"Custom"_s, isForXray() ? u"Xray"_s : QString(), protocol, u"Outbound"_s};
        words.removeAll(QString());
        return words.join(u' ');
    }

    QString Custom::address() const {
        if (type == QLatin1String(CustomOutbound)) return egress().value("server"_L1).toString();
        if (type == QLatin1String(CustomXrayOutbound)) return XrayServerAddress(egress()).host.toString();
        return {};
    }

    QString Custom::shownAddress() const {
        if (type == QLatin1String(CustomOutbound)) return ::DisplayAddress(address(), egress().value("server_port"_L1).toInt());
        if (type == QLatin1String(CustomXrayOutbound)) return ::DisplayAddress(address(), XrayServerAddress(egress()).port.toInt());
        return {};
    }

    void Custom::dropForeign(Validation::Issues &into) {
        auto root = QString2QJsonObject(config);
        const bool isWhole = type == QLatin1String(CustomFullConfig) || type == QLatin1String(CustomXrayFullConfig);
        // What is of no known kind goes to sing-box as an outbound.
        const bool isChanged = isWhole ? (isForXray() ? CleanXrayConfig(root, into) : CleanSingBoxConfig(root, into))
                                       : (isForXray() ? CleanXrayOutbound(root, {}, into) : CleanSingBoxOutbound(root, {}, into));
        if (isChanged) config = QJsonObject2QString(root, false);
    }

    QString Checks::CustomConfig(const QString &subtype, const QString &text) {
        if (const auto problem = Validation::JsonObject(text, Validation::Empty::Required); !problem.isEmpty()) {
            return hasJsonComment(text) ? problem + u' ' + ValidationText::tr("Comments are not allowed in the JSON.") : problem;
        }
        const auto root = QString2QJsonObject(text);
        const auto isMissing = [&root](const QString &key) { return anySpelling(root, key).toString().trimmed().isEmpty(); };
        if (subtype == QLatin1String(Custom::CustomOutbound)) {
            return isMissing(u"type"_s) ? ValidationText::tr("Add the outbound type, for example \"type\": \"socks\".") : QString();
        }
        if (subtype == QLatin1String(Custom::CustomXrayOutbound)) {
            return isMissing(u"protocol"_s) ? ValidationText::tr("Add the protocol, for example \"protocol\": \"vless\".") : QString();
        }
        const bool isWhole = subtype == QLatin1String(Custom::CustomFullConfig) || subtype == QLatin1String(Custom::CustomXrayFullConfig);
        const auto outbounds = anySpelling(root, u"outbounds"_s);
        if (!isWhole || outbounds.isUndefined() || outbounds.isArray()) return {};
        return ValidationText::tr("\"outbounds\" must be a list, for example \"outbounds\": [].");
    }

    void Custom::check(Validation::Issues &into) const {
        Server::check(into);
        const XrayReport report(into, {});
        static const QStringList kinds{CustomOutbound, CustomFullConfig, CustomXrayOutbound, CustomXrayFullConfig};
        if (!kinds.contains(type)) {
            const auto problem = Validation::OneOf(type, kinds, Validation::Empty::Required);
            report.error(u"subtype"_s, problem.isEmpty() ? ValidationText::tr("Must not contain spaces.") : problem, type);
            return;
        }
        report.error(u"config"_s, Checks::CustomConfig(type, config));
        if (!isForXray()) return;
        auto root = QString2QJsonObject(config);
        if (type == QLatin1String(CustomXrayOutbound)) {
            Configs::Checks::XrayXHTTPDownloadLeg(into, {}, root);
            return;
        }
        EditXrayItems(root, u"outbounds"_s, [&into](const QJsonObject &outbound, const QString &at) {
            Configs::Checks::XrayXHTTPDownloadLeg(into, at, outbound);
            return false;
        });
    }
} // namespace Configs
