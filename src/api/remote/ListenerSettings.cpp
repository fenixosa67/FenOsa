// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Overlay.hpp"

#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"

#include <QRegularExpression>

#include <algorithm>

namespace RemoteApi {
    namespace {
        Overlay installedOverlay;

        std::optional<quint16> portFromText(const QString &text) {
            static const QRegularExpression form(QStringLiteral("^[0-9]{1,5}$"));
            const auto number = form.match(text).hasMatch() ? text.toUInt() : 0;
            if (number < 1 || number > 65535) return std::nullopt;
            return static_cast<quint16>(number);
        }

        // Qt also takes short forms such as "10" and "127.1", which are more likely a slip than an address.
        bool isWholeAddress(const QString &text) { return text.contains(QLatin1Char(':')) || text.count(QLatin1Char('.')) == 3; }

        // The part of "HOST:PORT" before the colon. Returns what is wrong with it.
        QString readListenHost(const QString &host, const QString &whole, QHostAddress &address) {
            if (host.isEmpty() || host == QLatin1String("*")) {
                address = QHostAddress(QHostAddress::Any);
                return {};
            }
            if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']'))) {
                const bool good = address.setAddress(host.sliced(1).chopped(1)) && address.protocol() == QAbstractSocket::IPv6Protocol;
                return good ? QString() : QStringLiteral("\"%1\" is not an IPv6 address").arg(host);
            }
            if (host.contains(QLatin1Char(':'))) {
                return QStringLiteral("\"%1\": write an IPv6 address in brackets, as in [::1]:19095").arg(whole);
            }
            const bool good = isWholeAddress(host) && address.setAddress(host) && address.protocol() == QAbstractSocket::IPv4Protocol;
            return good ? QString() : QStringLiteral("\"%1\" is not an IP address; host names are not accepted").arg(host);
        }
    }

    Config ConfigFromSettings() {
        const auto &settings = *Configs::dataManager->settingsRepo;
        Config config;
        config.enabled = settings.remote_api_enable;
        config.lan = settings.remote_api_lan;
        if (settings.remote_api_port >= 1 && settings.remote_api_port <= 65535) config.port = static_cast<quint16>(settings.remote_api_port);
        config.key = KeyFromText(settings.remote_api_key);
        config.allow = ParseAllowList(settings.remote_api_allow);
        config.adminLan = settings.remote_api_admin_lan;
        return config;
    }

    void SetOverlay(const Overlay &overlay) { installedOverlay = overlay; }

    const Overlay &CurrentOverlay() { return installedOverlay; }

    bool ParseListen(const QString &text, Overlay *overlay, QString *error) {
        const auto value = text.trimmed();
        const auto is = [&value](const char *word) { return value.compare(QLatin1String(word), Qt::CaseInsensitive) == 0; };
        if (is("off") || is("none")) {
            overlay->enabled = false;
            return true;
        }

        const auto colon = value.lastIndexOf(QLatin1Char(':'));
        const auto port = portFromText(value.sliced(colon + 1)); // the whole text when there is no colon
        if (!port) {
            *error = QStringLiteral("\"%1\" needs a port from 1 to 65535: PORT, IPv4:PORT, [IPv6]:PORT, *:PORT or off").arg(value);
            return false;
        }
        QHostAddress address;
        if (colon >= 0) {
            const auto problem = readListenHost(value.first(colon), value, address);
            if (!problem.isEmpty()) {
                *error = problem;
                return false;
            }
        }
        overlay->enabled = true;
        overlay->address = address;
        overlay->port = port;
        return true;
    }

    QList<QPair<QHostAddress, int>> ParseAllowList(const QString &text) {
        static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
        QList<QPair<QHostAddress, int>> subnets;
        for (const auto &entry : text.split(separators, Qt::SkipEmptyParts)) {
            const auto slash = entry.indexOf(QLatin1Char('/'));
            const auto host = slash < 0 ? entry : entry.first(slash);
            if (!isWholeAddress(host)) continue;
            const auto one = host.contains(QLatin1Char(':')) ? QLatin1String("/128") : QLatin1String("/32");
            const auto subnet = QHostAddress::parseSubnet(slash < 0 ? entry + one : entry);
            if (subnet.second >= 0) subnets << subnet;
        }
        return subnets;
    }

    Effective EffectiveConfig() {
        Effective result;
        result.config = ConfigFromSettings();
        const auto &overlay = installedOverlay;
        if (!overlay.headless) return result;

        auto &config = result.config;
        // Without a window the API is the only way in, so "off" in the settings does not count, nor do the settings that go with it.
        if (!config.enabled) {
            config = Config{.enabled = true, .key = overlay.key};
            result.keyFile = overlay.defaultKeyFile;
            result.source = ConfigSource::Default;
        }
        if (!overlay.enabled.value_or(true)) {
            config.enabled = false;
            result.source = overlay.listenSource;
            return result;
        }
        if (overlay.port) {
            config.address = overlay.address.isNull() ? QHostAddress(QHostAddress::LocalHost) : overlay.address;
            config.port = *overlay.port;
            config.lan = !config.address.isLoopback();
            result.explicitListen = true;
            result.source = overlay.listenSource;
        }
        if (!overlay.keyFile.isEmpty()) {
            config.key = overlay.key;
            result.keyFile = overlay.keyFile;
        }
        config.adminLan = overlay.adminLan.value_or(config.adminLan);
        if (overlay.allow) config.allow = ParseAllowList(*overlay.allow);
        return result;
    }
}
