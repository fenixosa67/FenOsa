// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Checks.h"
#include "include/startup/OpenFolder.h"

#include <QSslSocket>

namespace Headless::Preflight {
    namespace {
        // Qt loads TLS as a plugin, and the plugin needs a library of the system.
        Finding judgeTls() {
            if (QSslSocket::supportsSsl()) {
                return {Verdict::Ok, QStringLiteral("TLS: %1 (%2 backend)").arg(QSslSocket::sslLibraryVersionString(), QSslSocket::activeBackend()), {}};
            }
            const auto backends = QSslSocket::availableBackends();
            const auto found = backends.isEmpty() ? QStringLiteral("none found") : QStringLiteral("found: ") + backends.join(QStringLiteral(", "));
#ifdef Q_OS_LINUX
            const auto fix = QStringLiteral("install OpenSSL 3 (Debian and Ubuntu: libssl3; Fedora: openssl-libs; Alpine: libssl3), and keep the "
                                            "release's usr/plugins/tls directory next to FenOsa");
#else
            const auto fix = QStringLiteral("reinstall FenOsa: its TLS plugin is missing");
#endif
            return {Verdict::Failure,
                    QStringLiteral("TLS: no usable TLS backend (%1); subscription updates and the other downloads FenOsa makes fail").arg(found), {fix}};
        }
    } // namespace

    void checkTls(Survey &survey) {
        Fenosa::useBundledPlugins();
        survey.report.add(judgeTls());
    }
} // namespace Headless::Preflight
