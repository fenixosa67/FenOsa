// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayTransports.h"

#include <array>
#include <climits>
#include <cmath>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        namespace Wire = Wire;

        // The path and the headers are saved in another form than links have them.
        const Wire::Table<XrayUpgradeRequest> &xrayUpgradeTable() {
            using Wire::Setting;
            using Request = XrayUpgradeRequest;
            static const Wire::Table<Request> table{
                Setting("host", &Request::host).asHost(),
                Setting("path", &Request::path).onlyInLinks().when([](const Request &request) { return request.path != "/"_L1; }),
                Setting("ed", &Request::ed).onlyInLinks(),
                Setting("headers", &Request::headers).onlyInLinks().listed(&XrayHeadersFromLink, [](const QStringList &items) { return items.join(u'|'); }),
            };
            return table;
        }

        const Wire::Table<xrayWS> &xrayWebSocketTable() {
            static const Wire::Table<xrayWS> table{
                Wire::Setting("heartbeatPeriod", &xrayWS::heartbeatPeriod).inLinks("heartbeat_period").readAs({u"heartbeat_period"_s, u"heartbeatPeriod"_s}),
            };
            return table;
        }

        const Wire::Table<xrayGRPC> &xrayGrpcTable() {
            using Wire::Setting;
            static const Wire::Table<xrayGRPC> table{
                Setting("authority", &xrayGRPC::authority).asHost(),
                Setting("serviceName", &xrayGRPC::serviceName),
                Setting("multiMode", &xrayGRPC::multiMode).onlyInJson(),
            };
            return table;
        }

        struct KcpSetting {
            const char *key;
            qint64 xrayKCP::*field;
            qint64 least, most;
        };

        constexpr std::array<KcpSetting, 6> kcpSettings{{
            // A full packet has to fit into a buffer of 8192 bytes, or the core crashes.
            {"mtu", &xrayKCP::mtu, 21, 8192},
            {"tti", &xrayKCP::tti, 10, 1000},
            {"uplinkCapacity", &xrayKCP::uplinkCapacity, 0, UINT32_MAX},
            {"downlinkCapacity", &xrayKCP::downlinkCapacity, 0, UINT32_MAX},
            {"cwndMultiplier", &xrayKCP::cwndMultiplier, 1, UINT32_MAX},
            {"maxSendingWindow", &xrayKCP::maxSendingWindow, 0, UINT32_MAX},
        }};
        // The ones that links have.
        constexpr std::array kcpLinkSettings{kcpSettings[0], kcpSettings[1]};

        QString kcpProblem(const KcpSetting &setting, const QString &text, qint64 mtu) {
            if (const auto problem = Validation::Int(text, setting.least, setting.most); !problem.isEmpty()) return problem;
            const auto window = Validation::ToInt(text.trimmed());
            if (setting.field != &xrayKCP::maxSendingWindow || !window || mtu <= 0 || *window >= mtu) return {};
            return ValidationText::tr("Must be at least the MTU (%1).").arg(mtu);
        }

        // Anything but a number stays out, so that Xray's own value is used.
        QString kcpText(const QJsonValue &value) {
            if (value.isString()) return value.toString().trimmed();
            if (!value.isDouble()) return {};
            const double number = value.toDouble();
            const bool isWhole = std::abs(number) < 1e15 && number == std::floor(number);
            return isWhole ? QString::number(static_cast<qint64>(number)) : QString::number(number);
        }
    }

    QStringList XrayHeadersFromLink(const QString &text, const QString &key) {
        if (text.isEmpty()) return {};
        const auto items = text.split(u'|');
        if (items.size() % 2 == 0) return items;
        ParseDiag::Warn(key, ValidationText::tr("The headers must alternate names and values separated by |, for example User-Agent|curl, so they were ignored."));
        return {};
    }

    // --- WebSocket and HTTPUpgrade ---

    void XrayUpgradeRequest::takePath(const QString &whole) {
        const auto parts = whole.split("?ed="_L1);
        path = parts.first();
        if (parts.size() > 1) ed = parts.at(1).toInt();
    }

    void XrayUpgradeRequest::readLink(const Wire::LinkIn &link) {
        xrayUpgradeTable().read(*this, link);
    }

    void XrayUpgradeRequest::readSaved(const QJsonObject &object) {
        xrayUpgradeTable().read(*this, object);
        if (const auto whole = object["path"_L1]; !whole.isUndefined()) takePath(whole.toString());
        if (const auto pairs = object["headers"_L1]; pairs.isObject()) headers = jsonObjectToQStringList(pairs.toObject());
    }

    void XrayUpgradeRequest::readClash(const clash::Entry &entry) {
        const auto &options = entry.ws_opts;
        if (!options.path.empty()) takePath(QString::fromStdString(options.path));
        // Xray has a field for the host. Clash uses the server name only when no header names one.
        for (const auto &[key, value] : options.headers) {
            const auto name = QString::fromStdString(key), text = QString::fromStdString(value);
            if (name.compare("Host"_L1, Qt::CaseInsensitive) != 0) headers << name << text;
            else if (host.isEmpty()) host = text;
        }
        if (host.isEmpty()) host = QString::fromStdString(entry.servername);
    }

    void XrayUpgradeRequest::writeLink(QUrlQuery &into) const {
        xrayUpgradeTable().write(*this, into);
    }

    QJsonObject XrayUpgradeRequest::saved() const {
        QJsonObject object;
        xrayUpgradeTable().write(*this, object);
        if (!path.isEmpty()) object.insert("path"_L1, ed > 0 ? path + "?ed="_L1 + QString::number(ed) : path);
        if (!headers.isEmpty()) object.insert("headers"_L1, qStringListToJsonObject(headers));
        return object;
    }

    void xrayHttpUpgrade::check(const XrayReport &report) const {
        report.error(u"headers"_s, Checks::XrayHeadersHost(headers));
    }

    void xrayWS::readLink(const Wire::LinkIn &link) {
        XrayUpgradeRequest::readLink(link);
        xrayWebSocketTable().read(*this, link);
    }

    void xrayWS::readSaved(const QJsonObject &object) {
        XrayUpgradeRequest::readSaved(object);
        xrayWebSocketTable().read(*this, object);
    }

    void xrayWS::writeLink(QUrlQuery &into) const {
        XrayUpgradeRequest::writeLink(into);
        xrayWebSocketTable().write(*this, into);
    }

    QJsonObject xrayWS::saved() const {
        auto object = XrayUpgradeRequest::saved();
        xrayWebSocketTable().write(*this, object);
        return object;
    }

    // --- gRPC ---

    void xrayGRPC::readLink(const Wire::LinkIn &link) {
        xrayGrpcTable().read(*this, link);
        if (link.text(u"mode"_s) == "multi"_L1) multiMode = true;
    }

    void xrayGRPC::readSaved(const QJsonObject &object) {
        xrayGrpcTable().read(*this, object);
    }

    void xrayGRPC::readClash(const clash::Entry &entry) {
        const auto &name = entry.grpc_opts.grpc_service_name;
        // The name that Clash uses by itself. With an empty one Xray would ask for //Tun.
        serviceName = name.empty() ? u"GunService"_s : QString::fromStdString(name);
    }

    void xrayGRPC::writeLink(QUrlQuery &into) const {
        xrayGrpcTable().write(*this, into);
        if (multiMode) into.addQueryItem(u"mode"_s, u"multi"_s);
    }

    QJsonObject xrayGRPC::saved() const {
        QJsonObject object;
        xrayGrpcTable().write(*this, object);
        return object;
    }

    // --- mKCP ---

    void xrayKCP::readLink(const Wire::LinkIn &link) {
        for (const auto &setting : kcpLinkSettings) {
            const auto key = QString::fromLatin1(setting.key);
            if (!link.has(key)) continue;
            const auto text = link.text(key).trimmed();
            if (!AcceptOptional(key, kcpProblem(setting, text, mtu), text)) continue;
            if (const auto number = Validation::ToInt(text)) this->*setting.field = *number;
        }
    }

    void xrayKCP::readSaved(const QJsonObject &object) {
        for (const auto &setting : kcpSettings) {
            const auto key = QString::fromLatin1(setting.key);
            if (!object.contains(key)) continue;
            const auto text = kcpText(object.value(key));
            if (ParseDiag::Active() && !AcceptOptional("kcpSettings."_L1 + key, kcpProblem(setting, text, mtu), text)) continue;
            if (const auto number = Validation::ToInt(text)) this->*setting.field = *number;
        }
    }

    void xrayKCP::writeLink(QUrlQuery &into) const {
        for (const auto &setting : kcpLinkSettings) into.addQueryItem(QString::fromLatin1(setting.key), QString::number(this->*setting.field));
    }

    QJsonObject xrayKCP::saved() const {
        QJsonObject object;
        for (const auto &setting : kcpSettings) object.insert(QLatin1StringView(setting.key), this->*setting.field);
        return object;
    }

    void xrayKCP::check(const XrayReport &report) const {
        for (const auto &setting : kcpSettings) {
            const auto text = QString::number(this->*setting.field);
            report.error(QString::fromLatin1(setting.key), kcpProblem(setting, text, mtu), text);
        }
    }

    namespace Checks {
        QString XrayHeadersHost(const QStringList &pairs) {
            for (qsizetype i = 0; i < pairs.size(); i += 2) {
                if (pairs[i].trimmed().compare("Host"_L1, Qt::CaseInsensitive) != 0) continue;
                return ValidationText::tr("Remove the Host header and put the host in the Host field instead.");
            }
            return {};
        }
    }
}
