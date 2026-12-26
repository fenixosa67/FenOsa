// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/Download.h"

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/net/Http.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/ServerNotes.h"

#include <QDateTime>
#include <QHostAddress>
#include <QLocale>
#include <QObject>
#include <QUrl>

#include <algorithm>

namespace Subscription {
    namespace {
        // A longer value, or one with a line break, would spoil the request.
        bool fitsHeader(const QString &value) {
            constexpr qsizetype limit = 1000;
            return !value.isEmpty() && value.size() < limit && !value.contains(QLatin1Char('\n')) && !value.contains(QLatin1Char('\r'));
        }

        void replaceIfFit(QString &field, const QString &value) {
            if (fitsHeader(value)) field = value;
        }

        // The setting "hwid=…, os=…, osVersion=…, model=…".
        void applyDeviceSetting(DeviceDetails &device, const QString &text) {
            for (const auto &item : text.split(QLatin1Char(','))) {
                const auto name = item.section(QLatin1Char('='), 0, 0).trimmed().toLower();
                const auto value = item.section(QLatin1Char('='), 1).trimmed();
                if (name == QLatin1String("hwid")) replaceIfFit(device.hwid, value);
                if (name == QLatin1String("os")) replaceIfFit(device.os, value);
                if (name == QLatin1String("osversion")) replaceIfFit(device.osVersion, value);
                if (name == QLatin1String("model")) replaceIfFit(device.model, value);
            }
        }

        Http::Headers deviceHeaders(const DeviceDetails &device) {
            Http::Headers headers;
            const std::pair<const char *, QString> all[]{
                {"x-hwid", device.hwid}, {"x-device-os", device.os}, {"x-ver-os", device.osVersion}, {"x-device-model", device.model}};
            for (const auto &[name, value] : all) {
                if (fitsHeader(value)) headers.append({name, value.toUtf8()});
            }
            return headers;
        }

        QSsl::SslProtocol tlsOf(Configs::subTlsVersion version) {
            if (version == Configs::subTlsVersion::tls12) return QSsl::TlsV1_2;
            if (version == Configs::subTlsVersion::tls13) return QSsl::TlsV1_3;
            return QSsl::SecureProtocols;
        }

        // Remnawave and 3x-ui answer in headers, PasarGuard in the text of an error 403.
        HwidAnswer deviceAnswerIn(const Http::Response &response) {
            const auto says = [&response](QByteArrayView header) {
                return response.header(header).trimmed().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
            };
            const auto forbids = [&response](QByteArrayView text) { return response.status == 403 && response.data.contains(text); };
            return {.active = says("x-hwid-active"),
                    .notSupported = says("x-hwid-not-supported") || forbids("HWID header required"),
                    .limitReached = says("x-hwid-max-devices-reached") || forbids("Device limit reached"),
                    .blocked = says("x-hwid-blocked"),
                    .status = response.status};
        }

        QString requestProblem(const QString &url, const RequestIdentity &identity) {
            if (const auto problem = TransportProblem(url); !problem.isEmpty()) return problem;
            if (identity.sendHwid && QUrl(url).scheme() != QLatin1String("https")) return QObject::tr("Sending a device ID requires HTTPS.");
            return {};
        }

        Http::Response request(const QString &url, const RequestIdentity &identity) {
            Http::Options options;
            options.subscriptionDownload = true;
            options.maxBytes = 64LL * 1024 * 1024;
            options.userAgent = identity.userAgent;
            options.tls = tlsOf(identity.tlsVersion);
            options.http2 = identity.httpVersion != Configs::subHttpVersion::http11;
            if (identity.sendHwid) {
                options.headers = deviceHeaders(identity.device);
                // The ID goes to the server the user allowed, and to nobody else.
                options.sameOriginOnly = true;
                options.strictTls = true;
            }
            return Http::Get(url, options);
        }

        // Some providers serve only the apps they know by name. The others get an error that looks like a breakdown, without a word about why.
        constexpr QLatin1String knownNames[]{QLatin1String("INCY/2.1.0"), QLatin1String("Happ/2.0")};

        bool onlyPlaceholders(const QByteArray &body) {
            auto text = body.trimmed();
            if (!text.contains("://")) text = QByteArray::fromBase64(text);
            bool found = false;
            for (auto line : text.split('\n')) {
                line = line.trimmed();
                if (line.isEmpty() || line.startsWith('#') || line.startsWith("//")) continue;
                if (!line.contains("://")) return false;
                found = true;
                if (!line.contains("@0.0.0.0:1") && !line.contains("@127.0.0.1:1")) return false;
            }
            return found;
        }

        bool refusedSilently(const Download &download) {
            const int status = download.device.status;
            return onlyPlaceholders(download.body) || (!download.ok() && !download.device.refused() &&
                                                       (status == 403 || status == 404 || status == 406 || status == 451 || status >= 500));
        }
    }

    RequestIdentity ResolveIdentity(const Configs::Group *group) {
        const auto &settings = Configs::Settings();
        const auto within = [](int value, auto last) { return static_cast<decltype(last)>(std::clamp(value, 0, static_cast<int>(last))); };
        RequestIdentity identity{.userAgent = settings.GetUserAgent(),
                                 .sendHwid = settings.sub_send_hwid,
                                 .device = Device::Details(),
                                 .tlsVersion = within(settings.sub_tls_version, Configs::subTlsVersion::tls13),
                                 .httpVersion = within(settings.sub_http_version, Configs::subHttpVersion::http11)};
        applyDeviceSetting(identity.device, settings.sub_custom_hwid_params);
        if (group == nullptr) return identity;

        const auto &own = group->sub_options;
        replaceIfFit(identity.userAgent, own.user_agent);
        identity.tlsVersion = own.tls_version.value_or(identity.tlsVersion);
        identity.httpVersion = own.http_version.value_or(identity.httpVersion);
        if (own.send_hwid != Configs::sendHwid::keepDefault) identity.sendHwid = own.send_hwid == Configs::sendHwid::on;
        replaceIfFit(identity.device.hwid, own.hwid);
        replaceIfFit(identity.device.os, own.hwid_os);
        replaceIfFit(identity.device.osVersion, own.hwid_os_version);
        replaceIfFit(identity.device.model, own.hwid_model);
        return identity;
    }

    QString TransportProblem(const QString &url) {
        const QUrl address(url);
        if (address.scheme() != QLatin1String("http") || !Configs::Settings().fenosa_https_only) return {};
        if (address.host() == QLatin1String("localhost") || QHostAddress(address.host()).isLoopback()) return {};
        return QObject::tr("Ссылка http:// не защищена: по дороге её может прочитать и подменить кто угодно. Попросите у провайдера https://");
    }

    namespace {
        Download fetchOnce(const QString &url, const QString &title, const RequestIdentity &identity) {
            const auto failed = [&title](Download &&download) {
                // The page that came with the error stays out of the log: it may repeat the request with the device ID.
                LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("Requesting subscription %1 error: %2").arg(title, download.error));
                return download;
            };
            if (const auto problem = requestProblem(url, identity); !problem.isEmpty()) return failed({.error = problem});

            LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Requesting subscription: %1").arg(title));
            const auto response = request(url, identity);
            Download result{.device = deviceAnswerIn(response)};
            if (!response.error.isEmpty()) {
                result.error = ServerNotes::withoutAddresses(response.error, url);
                return failed(std::move(result));
            }

            result.body = response.data;
            result.info = ServerNotes::read([&response](QByteArrayView name) { return response.header(name); }, result.body);
            result.routing = response.header("routing").trimmed();
            result.fileName = ServerNotes::fileName(response.header("Content-Disposition"));

            if (const auto &info = result.info; info.refill > 0) {
                const auto date = QLocale().toString(QDateTime::fromSecsSinceEpoch(info.refill), QLocale::ShortFormat);
                LogForUser(QObject::tr("Subscription traffic of %1 resets on %2").arg(title, date));
            }
            LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("Subscription request fininshed: %1").arg(title));
            if (result.info.server_interval > 0) {
                LogForUser(QObject::tr("Subscription server update interval: %1 hour(s)").arg(result.info.server_interval));
            }
            return result;
        }
    }

    Download Fetch(const QString &url, const QString &title, const RequestIdentity &identity) {
        auto download = fetchOnce(url, title, identity);
        // A name that the user has chosen stays.
        if (!refusedSilently(download) || identity.userAgent != Configs::Settings().GetUserAgent(true)) return download;
        for (const auto &name : knownNames) {
            LogForUser(QObject::tr("Провайдер не отдал %1 приложению Feno (ошибка %2). Пробуем с именем %3.").arg(title).arg(download.device.status).arg(name));
            auto other = identity;
            other.userAgent = name;
            auto answer = fetchOnce(url, title, other);
            // A refusal with a reason, such as the limit of devices, tells the user more than the silent one.
            if ((answer.ok() && !onlyPlaceholders(answer.body)) || answer.device.refused()) return answer;
        }
        return download;
    }

    bool IsWebPage(const QByteArray &body) {
        const auto text = Text::trimmed(Text::bytes(body));
        return Text::startsWith(text, "<!doctype html") || Text::startsWith(text, "<html");
    }
}
