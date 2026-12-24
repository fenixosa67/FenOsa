// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/CoreOutput.h"

#include "include/base/App.h"
#include "include/base/Log.h"
#include "include/base/Notice.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineEvents.h"

#include <QObject>
#include <QProcess>

#include <optional>

namespace Engine {
    namespace {
        // The rest of the line after the marker.
        std::optional<QString> lineAfter(const char *marker, const QByteArray &output) {
            const auto at = output.indexOf(marker);
            if (at < 0) return std::nullopt;
            const auto rest = output.sliced(at + qsizetype(qstrlen(marker)));
            return QString::fromUtf8(rest.first(rest.contains('\n') ? rest.indexOf('\n') : rest.size())).trimmed();
        }

        void tellAboutForwarding(const QByteArray &output) {
            // The core writes it in core/internal/rpc/forwarding.go.
            const auto adapter = lineAfter("IPv4 forwarding is enabled on the Tun egress adapter: ", output);
            if (!adapter) return;
            PostNotice({NoticeLevel::Warning, QObject::tr("IPv4 forwarding breaks Tun mode"),
                        QObject::tr("IPv4 forwarding is on for the network adapter \"%1\", usually because Mobile Hotspot or Internet Connection Sharing is sharing it.\n\n"
                                    "Windows then ignores the adapter binding that keeps FenOsa's own connections out of the Tun, so they loop back into it and fail.\n\n"
                                    "To fix this, share the hotspot from the fenosa-tun adapter instead of \"%1\" (Settings > Mobile hotspot > Share my internet connection from), or turn the hotspot off while using Tun mode.")
                            .arg(*adapter)});
        }

#ifdef Q_OS_MACOS
        void tellAboutSystemDns(const QByteArray &output) {
            // The core writes it in core/internal/sysdns/keeper.go.
            const auto services = lineAfter("The system DNS could not be restored on: ", output);
            if (!services) return;
            PostNotice({NoticeLevel::Warning, QObject::tr("System DNS not restored"),
                        QObject::tr("After Tun stopped, FenOsa could not put back the DNS servers of these network services: %1. "
                                    "Websites may not load until they are restored.\n\n"
                                    "FenOsa keeps retrying in the background, and restarting FenOsa retries as well.")
                            .arg(*services)});
        }
#endif
    }

    void CoreOutput::standardOutput(const QByteArray &output) {
        if (output.contains("Extra process exited unexpectedly")) {
            LogForUser("Extra Core exited, stopping profile...");
            EngineEvents::ExtraCoreExited();
        }
        tellAboutForwarding(output);
#ifdef Q_OS_MACOS
        tellAboutSystemDns(output);
#endif
        if (!isFlooding(output.count('\n'))) LogForUser(output);
    }

    void CoreOutput::standardError(quint64 launch, const QByteArray &output) {
        m_lastWords.add(launch, output);
        LogForUser(output.trimmed());
    }

    bool CoreOutput::isFlooding(qsizetype moreLines) {
        constexpr qint64 countedMs = 1000;
        const qint64 now = MonotonicMs();
        if (now - m_countedSince >= countedMs) {
            m_countedSince = now;
            m_lines = 0;
        }
        const bool full = m_lines > Configs::Settings().max_log_line;
        m_lines += moreLines;
        return full;
    }

#ifdef Q_OS_MACOS
    void RestoreSystemDns(const QString &corePath) {
        auto *restore = new QProcess;
        restore->setProcessChannelMode(QProcess::MergedChannels);
        QObject::connect(restore, &QProcess::finished, restore, [restore](int exitCode, QProcess::ExitStatus status) {
            if (const auto said = QString::fromUtf8(restore->readAll()).trimmed(); !said.isEmpty()) LogForUser(said);
            if (status != QProcess::NormalExit || exitCode != 0) LOG_WARN(QStringLiteral("system DNS restore exited: code=%1").arg(exitCode));
            restore->deleteLater();
        });
        QObject::connect(restore, &QProcess::errorOccurred, restore, [restore](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) return; // the others are followed by finished()
            LOG_WARN("system DNS restore failed to start: " + restore->errorString());
            restore->deleteLater();
        });
        restore->start(corePath, {QStringLiteral("--restore-dns")});
    }
#endif
}
