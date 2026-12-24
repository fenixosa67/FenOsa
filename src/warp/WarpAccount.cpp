// FenOsa · 2026-12-23 · GPL-3.0
#include "include/warp/WarpAccount.h"

#include "include/api/RPC.h"
#include "include/base/Dialogs.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/net/Http.h"

#include <QMessageBox>
#include <QNetworkProxy>
#include <QObject>
#include <QUrl>

#include <optional>
#include <string>

namespace Warp {
    namespace {
        using CoreText = std::optional<std::string>;

        QString textFromCore(const CoreText &text) { return text ? QString::fromStdString(*text) : QString(); }

        // Why there is no answer; empty when there is one.
        QString coreProblem(bool answered, const CoreText &error) {
            return answered ? textFromCore(error) : QObject::tr("Failed to reach the core.");
        }

        // As the core takes it; empty for a direct connection.
        QString addressOfProxy(const std::optional<QNetworkProxy> &proxy) {
            if (!proxy) return {};
            QUrl url;
            url.setScheme(QStringLiteral("http"));
            url.setHost(proxy->hostName());
            url.setPort(proxy->port());
            if (!proxy->user().isEmpty()) {
                url.setUserName(proxy->user(), QUrl::DecodedMode);
                url.setPassword(proxy->password(), QUrl::DecodedMode);
            }
            return url.toString(QUrl::FullyEncoded);
        }

        libcore::WarpRegisterResponse registerThrough(const QString &proxy, const QString &tunnelType, bool &answered) {
            if (API::defaultClient == nullptr) return {};
            const auto &settings = Configs::Settings();
            // The settings window checks the delay only while it is in use.
            const auto delay = settings.warp_api_tls_fragment ? settings.warp_api_tls_fragment_fallback_delay.trimmed() : QString();
            return API::defaultClient->WarpRegister(&answered, tunnelType, proxy, settings.warp_api_hosts, settings.warp_api_tls_fragment,
                                                    settings.warp_api_tls_record_fragment, delay);
        }

        Identity identityFrom(const libcore::WarpRegisterResponse &reply) {
            return {
                .deviceId = textFromCore(reply.device_id),
                .token = textFromCore(reply.token),
                .privateKey = textFromCore(reply.private_key),
                .peerPublicKey = textFromCore(reply.peer_public_key),
                .endpoint = textFromCore(reply.endpoint),
                .ipv4 = textFromCore(reply.ipv4),
                .ipv6 = textFromCore(reply.ipv6),
                .reserved = QList<int>(reply.reserved.begin(), reply.reserved.end()),
            };
        }

        // An AmneziaWG config has room for five, I1 to I5.
        bool isCamouflage(const QStringList &packets) { return !packets.isEmpty() && packets.size() <= 5 && !packets.contains(QString()); }

        bool askForTerms(QWidget *parent) {
            QMessageBox box(QMessageBox::Question, QObject::tr("Cloudflare WARP"),
                            QObject::tr("Generating a WARP identity registers a new device with Cloudflare.<br><br>"
                                        "Do you accept the <a href=\"%1\">Cloudflare WARP terms of service</a>?")
                                .arg(QStringLiteral("https://www.cloudflare.com/application/terms/")),
                            QMessageBox::Yes | QMessageBox::No, parent);
            box.setTextFormat(Qt::RichText);
            box.setTextInteractionFlags(Qt::TextBrowserInteraction);
            return box.exec() == QMessageBox::Yes;
        }
    }

    std::shared_ptr<Identity> Register(const QString &tunnelType, QString *error) {
        const auto route = Http::RouteFor(false);
        *error = route.error;
        if (!error->isEmpty()) return nullptr;
        bool answered = false;
        const auto reply = registerThrough(addressOfProxy(route.proxy), tunnelType, answered);
        *error = coreProblem(answered, reply.error);
        return error->isEmpty() ? std::make_shared<Identity>(identityFrom(reply)) : nullptr;
    }

    QStringList MakeCamouflage(QString &error) {
        bool answered = false;
        libcore::GenQuicSignatureResponse reply;
        if (API::defaultClient != nullptr) reply = API::defaultClient->GenQuicSignature(&answered, QStringLiteral("www.cloudflare.com"));
        QStringList packets;
        for (const auto &packet : reply.packets) packets << QString::fromStdString(packet);
        error = coreProblem(answered, reply.error);
        if (error.isEmpty() && !isCamouflage(packets)) error = QObject::tr("The core returned an invalid QUIC signature.");
        if (error.isEmpty()) return packets;
        error = QObject::tr("Failed to generate WARP QUIC signature: %1").arg(error);
        return {};
    }
}
