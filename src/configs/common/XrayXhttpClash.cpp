// FenOsa · 2026-12-23 · GPL-3.0
#include <QJsonArray>

#include "include/base/Json.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/XrayTls.h"
#include "include/configs/common/XrayXhttp.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/TlsChecks.h"

// XHTTP as Clash writes it: "xhttp-opts" and the "download-settings" in them.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QString clashXhttpText(const std::string &text) {
            return QString::fromStdString(text);
        }

        // Xray's name of a setting and where the entry has it.
        template <typename Options>
        struct ClashXhttpKey {
            const char *key;
            std::string Options::*field;
        };

        constexpr ClashXhttpKey<clash::Xhttp> clashUploadKeys[] = {
            {"xPaddingBytes", &clash::Xhttp::x_padding_bytes},
            {"xPaddingKey", &clash::Xhttp::x_padding_key},
            {"xPaddingHeader", &clash::Xhttp::x_padding_header},
            {"xPaddingPlacement", &clash::Xhttp::x_padding_placement},
            {"xPaddingMethod", &clash::Xhttp::x_padding_method},
            {"uplinkHTTPMethod", &clash::Xhttp::uplink_http_method},
            {"uplinkDataPlacement", &clash::Xhttp::uplink_data_placement},
            {"uplinkDataKey", &clash::Xhttp::uplink_data_key},
            {"uplinkChunkSize", &clash::Xhttp::uplink_chunk_size},
            {"sessionIDPlacement", &clash::Xhttp::session_placement},
            {"sessionIDKey", &clash::Xhttp::session_key},
            {"sessionIDTable", &clash::Xhttp::session_table},
            {"sessionIDLength", &clash::Xhttp::session_length},
            {"seqPlacement", &clash::Xhttp::seq_placement},
            {"seqKey", &clash::Xhttp::seq_key},
            {"scMaxEachPostBytes", &clash::Xhttp::sc_max_each_post_bytes},
            {"scMinPostsIntervalMs", &clash::Xhttp::sc_min_posts_interval_ms},
        };

        constexpr ClashXhttpKey<clash::XhttpDownload> clashDownloadKeys[] = {
            {"xPaddingKey", &clash::XhttpDownload::x_padding_key},
            {"xPaddingHeader", &clash::XhttpDownload::x_padding_header},
            {"xPaddingPlacement", &clash::XhttpDownload::x_padding_placement},
            {"xPaddingMethod", &clash::XhttpDownload::x_padding_method},
        };

        constexpr ClashXhttpKey<clash::XhttpReuse> clashReuseKeys[] = {
            {"maxConcurrency", &clash::XhttpReuse::max_concurrency},
            {"maxConnections", &clash::XhttpReuse::max_connections},
            {"cMaxReuseTimes", &clash::XhttpReuse::c_max_reuse_times},
            {"hMaxRequestTimes", &clash::XhttpReuse::h_max_request_times},
            {"hMaxReusableSecs", &clash::XhttpReuse::h_max_reusable_secs},
        };

        void putText(QJsonObject &into, const QString &key, const QString &text) {
            if (!text.isEmpty()) into.insert(key, text);
        }

        template <typename Options, size_t count>
        void putClashKeys(QJsonObject &into, const Options &from, const ClashXhttpKey<Options> (&keys)[count]) {
            for (const auto &[key, field] : keys) putText(into, QString::fromLatin1(key), clashXhttpText(from.*field));
        }

        QJsonObject xmuxFromClash(const clash::XhttpReuse &reuse) {
            QJsonObject xmux;
            putClashKeys(xmux, reuse, clashReuseKeys);
            if (!reuse.h_keep_alive_period.empty()) xmux.insert("hKeepAlivePeriod"_L1, clashXhttpText(reuse.h_keep_alive_period).toLongLong());
            return xmux;
        }

        QJsonObject headersFromClash(const clash::TextTable &table) {
            QJsonObject headers;
            for (const auto &[name, value] : table) headers.insert(clashXhttpText(name), clashXhttpText(value));
            return headers;
        }

        // The second connection as Xray describes it. Clash takes whatever is not set for it from the first one.
        class ClashDownloadLeg {
        public:
            explicit ClashDownloadLeg(const clash::Entry &entry)
                : entry(entry), leg(entry.xhttp_opts.download_settings), greeting(leg.client_fingerprint.value_or(entry.client_fingerprint)),
                  isUploadReality(entry.tls && !entry.reality_opts.public_key.empty()), isUploadTls(entry.tls && !isUploadReality) {}

            [[nodiscard]] QJsonObject build(const QJsonObject &uploadExtra) const {
                QJsonObject object{{u"network"_s, u"xhttp"_s}, {u"port"_s, int(leg.port.value_or(entry.port))}, {u"xhttpSettings"_s, xhttp(uploadExtra)}};
                putText(object, u"address"_s, toAceHost(text(leg.server, entry.server).trimmed()));
                // The first connection uses its REALITY options only while TLS is on.
                const auto keys = leg.reality_opts.value_or(entry.tls ? entry.reality_opts : clash::Reality{});
                if (!keys.public_key.empty()) {
                    object.insert("security"_L1, u"reality"_s);
                    object.insert("realitySettings"_L1, reality(keys));
                } else if (leg.tls.value_or(entry.tls)) {
                    object.insert("security"_L1, u"tls"_s);
                    object.insert("tlsSettings"_L1, tls());
                }
                return object;
            }

        private:
            static QString own(const char *key) {
                return "xhttp-opts.download-settings."_L1 + QLatin1StringView(key);
            }

            static QString text(const std::optional<std::string> &value, const std::string &inherited) {
                return clashXhttpText(value.value_or(inherited));
            }

            [[nodiscard]] QString serverName() const {
                return toAceHost(text(leg.servername, entry.servername.empty() ? entry.sni : entry.servername).trimmed());
            }

            [[nodiscard]] QString fingerprint(bool isReality) const {
                const auto name = clashXhttpText(greeting).trimmed();
                const auto problem = Checks::XrayFingerprint(name, isReality);
                if (problem.isEmpty()) return name;
                // The first connection may have reported its name already.
                const bool isReported = !leg.client_fingerprint && entry.tls && !Checks::XrayFingerprint(name, isUploadReality).isEmpty();
                if (!isReported) AcceptOptional(leg.client_fingerprint ? own("client-fingerprint") : u"client-fingerprint"_s, problem, name);
                return {};
            }

            [[nodiscard]] QJsonObject reality(const clash::Reality &keys) const {
                const auto publicKey = ImportRealityPublicKey(clashXhttpText(keys.public_key)), shortId = clashXhttpText(keys.short_id).trimmed();
                if (leg.reality_opts) {
                    const auto report = [](const QString &field, const QString &problem) {
                        if (!problem.isEmpty()) ParseDiag::Error(field, problem);
                    };
                    report(own("reality-opts.public-key"), Checks::RealityPublicKey(publicKey, true));
                    report(own("reality-opts.short-id"), Checks::RealityShortId(shortId));
                }
                QJsonObject object{{u"show"_s, false}, {u"publicKey"_s, publicKey}};
                putText(object, u"serverName"_s, serverName());
                putText(object, u"shortId"_s, shortId);
                // REALITY cannot do without uTLS, so Xray chooses when it is turned off.
                const auto name = IsClashNoFingerprint(greeting) ? QString() : fingerprint(true);
                if (name.toLower() != tlsUnsafeFingerprint) putText(object, u"fingerprint"_s, name);
                return object;
            }

            [[nodiscard]] QJsonObject tls() const {
                QJsonObject object;
                putText(object, u"serverName"_s, serverName());
                QJsonArray protocols;
                for (const auto &item : leg.alpn.value_or(entry.alpn)) {
                    if (const auto name = clashXhttpText(item).trimmed(); !name.isEmpty()) protocols << name;
                }
                if (!protocols.isEmpty()) object.insert("alpn"_L1, protocols);
                putText(object, u"fingerprint"_s, IsClashNoFingerprint(greeting) ? tlsUnsafeFingerprint : fingerprint(false));

                const auto pin = text(leg.fingerprint, entry.fingerprint).trimmed();
                putText(object, u"pinnedPeerCertSha256"_s, pin);
                const auto problem = pin.isEmpty() ? QString() : Checks::XrayPinnedSha256(pin);
                if (!problem.isEmpty() && (leg.fingerprint || !isUploadTls)) {
                    ParseDiag::Error(leg.fingerprint ? own("fingerprint") : u"fingerprint"_s, problem);
                }
                putText(object, u"verifyPeerCertByName"_s, text(leg.name_cert_verify, entry.name_cert_verify).trimmed());
                if (leg.skip_cert_verify.value_or(entry.skip_cert_verify)) object.insert("allowInsecure"_L1, true);
                putText(object, u"echConfigList"_s, leg.ech_opts ? XrayEchFromClash(leg.ech_opts, own("ech-opts.config"))
                                                                 : XrayEchFromClash(entry.ech_opts, u"ech-opts.config"_s, !isUploadTls));
                return object;
            }

            [[nodiscard]] QJsonObject xhttp(QJsonObject extra) const {
                auto host = text(leg.host, entry.xhttp_opts.host);
                extra.remove("downloadSettings"_L1);
                if (leg.headers) {
                    auto headers = headersFromClash(*leg.headers);
                    // Xray has a field for the host and refuses the header.
                    for (const auto &name : headers.keys()) {
                        if (name.compare("Host"_L1, Qt::CaseInsensitive) != 0) continue;
                        const auto named = headers.take(name).toString();
                        if (host.isEmpty()) host = named;
                    }
                    extra.remove("headers"_L1);
                    if (!headers.isEmpty()) extra.insert("headers"_L1, headers);
                }
                putClashKeys(extra, leg, clashDownloadKeys);
                if (leg.x_padding_obfs_mode) extra.insert("xPaddingObfsMode"_L1, true);
                if (const auto xmux = xmuxFromClash(leg.reuse_settings); !xmux.isEmpty()) extra.insert("xmux"_L1, xmux);

                QJsonObject object{{u"mode"_s, leg.mode.empty() ? u"auto"_s : clashXhttpText(leg.mode)}};
                putText(object, u"host"_s, toAceHost(host));
                putText(object, u"path"_s, text(leg.path, entry.xhttp_opts.path));
                if (!extra.isEmpty()) object.insert("extra"_L1, extra);
                return object;
            }

            const clash::Entry &entry;
            const clash::XhttpDownload &leg;
            // The browser whose greeting is imitated.
            const std::string greeting;
            // What the first connection has checked and reported already.
            const bool isUploadReality, isUploadTls;
        };
    }

    void xrayXHTTP::readClash(const clash::Entry &entry) {
        const auto &options = entry.xhttp_opts;
        host = clashXhttpText(options.host);
        path = clashXhttpText(options.path);
        if (!options.mode.empty()) mode = clashXhttpText(options.mode);

        QJsonObject extra{{u"headers"_s, headersFromClash(options.headers)}, {u"xmux"_s, xmuxFromClash(options.reuse_settings)}};
        putClashKeys(extra, options, clashUploadKeys);
        extra.insert("noGRPCHeader"_L1, bool(options.no_grpc_header));
        extra.insert("xPaddingObfsMode"_L1, bool(options.x_padding_obfs_mode));
        readExtra(extra);

        // Before the second connection takes its values from here.
        dropUnusable();
        if (options.has_download_settings) downloadSettings = QJsonObject2QString(ClashDownloadLeg(entry).build(saved()["extra"_L1].toObject()), true);
    }
}
