// FenOsa · 2026-12-23 · GPL-3.0
#include <optional>

#include <QString>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/validation/ValidationText.h"

namespace clash {
    namespace {
        struct Refusal {
            const char *field;
            const char *wrapper;
        };

        std::optional<Refusal> refusedLayer(const Entry &entry) {
            if (entry.has_restls_opts) return Refusal{"restls-opts", "Restls"};
            if (entry.has_jls_opts) return Refusal{"jls-opts", "JLS"};
            if (entry.type == "vmess" && entry.has_tlsmirror_opts) return Refusal{"tlsmirror-opts", "TLSMirror"};
            if (entry.type == "trojan" && entry.ss_opts.enabled) return Refusal{"ss-opts", "Shadowsocks"};

            if (entry.network != "xhttp" || !entry.xhttp_opts.has_download_settings) return std::nullopt;
            constexpr auto downloadLeg = "xhttp-opts.download-settings";
            const auto &download = entry.xhttp_opts.download_settings;
            if (download.has_shadow_tls_opts) return Refusal{downloadLeg, "ShadowTLS"};
            if (download.has_restls_opts) return Refusal{downloadLeg, "Restls"};
            if (download.has_jls_opts) return Refusal{downloadLeg, "JLS"};
            return std::nullopt;
        }
    } // namespace

    bool ReportTlsWrapper(const Entry &entry, const char *protocol) {
        const auto name = QString::fromLatin1(protocol);
        // The one wrapper FenOsa can run, only not inside a single profile.
        if (entry.has_shadow_tls_opts) {
            Configs::ParseDiag::Error("shadow-tls-opts", ValidationText::tr("FenOsa runs %1 over ShadowTLS as a chain: add a ShadowTLS profile for this server, then a chain with that profile first and a %1 profile with TLS off second.").arg(name));
            return true;
        }
        const auto refusal = refusedLayer(entry);
        if (refusal) {
            Configs::ParseDiag::Error(refusal->field, ValidationText::tr("%1 inside %2 is not supported.").arg(name, QLatin1String(refusal->wrapper)));
        }
        return refusal.has_value();
    }
} // namespace clash
