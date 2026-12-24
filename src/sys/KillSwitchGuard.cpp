// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/KillSwitchGuard.h"

#include "include/base/Log.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/session/Core.h"
#include "include/sys/ChildGroup.h"
#include "include/sys/CoreElevation.hpp"
#include "include/sys/HostTun.hpp"
#include "include/sys/KillSwitch.hpp"
#include "include/sys/ServiceManager.hpp"

#include <QDeadlineTimer>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace Sys {
    namespace {
        constexpr int kGuardReadyMs = 15'000;
        constexpr int kGuardLeaveMs = 5'000;
        constexpr int kGuardsLeaveAtExitMs = 3'000;
        constexpr int kGuardKilledMs = 1'000;

        // macOS names its Tun devices itself; there the guard goes by the addresses.
        QString guardedTun() {
#ifdef Q_OS_MACOS
            return {};
#else
            return QString::fromLatin1(HostTun::kTunName);
#endif
        }

        // The bridge of the VPN outbound with its own IP address, see "bridge_name" in configs/build/Outbounds.cpp.
        QString guardedBridge() {
#ifdef Q_OS_LINUX
            if (Configs::Settings().vpn_l3_bridge) return QStringLiteral("fenosa-br");
#endif
            return {};
        }

        QByteArray compactJson(const QJsonObject &object) {
            return QJsonDocument(object).toJson(QJsonDocument::Compact);
        }

        void tellUserOfGuard(const QString &line) {
            LogForUser(QStringLiteral("[Kill switch] ") + line);
        }
    }

    bool GuardFailure::lasting() const {
        return code == kPrivilege || code == kUnsupported || code == kConfig || code == kOverridden;
    }

    QString GuardRules::nativePath(const QString &path) {
        const QString trimmed = path.trimmed();
        if (trimmed.isEmpty()) return {};
        // The guard ignores relative paths. The core would resolve them from the same folder.
        return QDir::toNativeSeparators(QDir::cleanPath(QDir::current().absoluteFilePath(trimmed)));
    }

    bool GuardRules::permit(const QString &corePath) const {
        return extraCores.contains(nativePath(corePath), Qt::CaseInsensitive);
    }

    GuardRules GuardRules::fromSettings(quint16 apiPort) {
        const auto &settings = Configs::Settings();
        GuardRules rules;
#ifdef Q_OS_WIN
        for (const QString &path : settings.extraCorePaths) {
            if (const QString native = nativePath(path); !native.isEmpty() && !rules.permit(native)) rules.extraCores << native;
        }
#endif
        rules.json = compactJson({
            {"allow_lan", !settings.disable_private_range_bypass},
            {"api_port", apiPort},
            {"bridge_name", guardedBridge()},
            {"extra_paths", QJsonArray::fromStringList(rules.extraCores)},
            {"tun_cidrs", QJsonArray{settings.vpn_tun_ipv4_cidr, settings.vpn_tun_ipv6_cidr}},
            {"tun_name", guardedTun()},
        });
        return rules;
    }

    KillSwitchGuard::KillSwitchGuard(GuardRules rules, bool succeeds, QObject *parent)
        : QObject(parent), m_rules(std::move(rules)), m_order(m_rules.json) {
        if (succeeds) {
            // The other guard's rules are in force all the time, so no connection can have slipped past: macOS need not drop them all.
            auto order = QJsonDocument::fromJson(m_order).object();
            order.insert(QStringLiteral("keep_states"), true);
            m_order = compactJson(order);
        }
        m_patience.setSingleShot(true);
        connect(&m_patience, &QTimer::timeout, this, &KillSwitchGuard::onSilence);

        // Its input stays open afterwards; that is what keeps the rules alive.
        connect(&m_process, &QProcess::started, this, [this] {
            if (!m_isClosing) m_process.write(m_order + '\n');
        });
        connect(&m_process, &QProcess::readyReadStandardOutput, this, &KillSwitchGuard::readOutput);
        connect(&m_process, &QProcess::readyReadStandardError, this, &KillSwitchGuard::readErrors);
        connect(&m_process, &QProcess::errorOccurred, this, &KillSwitchGuard::onProcessError);
        connect(&m_process, &QProcess::finished, this, &KillSwitchGuard::onFinished);
    }

    void KillSwitchGuard::start() {
        m_patience.start(kGuardReadyMs);
        auto environment = ServiceManager::ChildEnvironment();
        CoreElevation::ApplyEnvironment(environment);
        m_process.setProcessEnvironment(environment);
        ChildGroup::Prepare(&m_process);
        m_process.start(Core::ProgramPath(), {QStringLiteral("--guard")});
    }

    void KillSwitchGuard::expectEnd() {
        m_isClosing = true;
        m_patience.stop();
    }

    void KillSwitchGuard::close() {
        if (m_isClosing) return;
        expectEnd();
        if (!isRunning()) {
            deleteLater();
            return;
        }
        m_process.closeWriteChannel();
        QTimer::singleShot(kGuardLeaveMs, this, [this] {
            if (!isRunning()) return;
            LOG_WARN("kill switch: a closed guard is still running, stopping it");
            stopHard();
        });
    }

    void KillSwitchGuard::closeAndWait(const QList<KillSwitchGuard *> &guards) {
        for (auto *guard : guards) {
            guard->expectEnd();
            if (guard->isRunning()) guard->m_process.closeWriteChannel();
        }
        const QDeadlineTimer together(kGuardsLeaveAtExitMs);
        for (auto *guard : guards) {
            if (guard->isRunning()) guard->m_process.waitForFinished(int(qMax<qint64>(0, together.remainingTime())));
        }
        for (auto *guard : guards) {
            if (!guard->isRunning()) continue;
            LOG_WARN("kill switch: a guard did not exit after its input closed, stopping it");
            guard->stopHard();
            guard->m_process.waitForFinished(kGuardKilledMs);
        }
    }

    void KillSwitchGuard::stopHard() {
#ifdef Q_OS_MACOS
        // Never SIGKILL there: pf keeps the rules until the guard itself removes them.
        m_process.terminate();
#else
        m_process.kill();
#endif
    }

    // Lines of the guard: "READY", "WARN <text>", "ERROR <code> <text>", "FAIL <code> <text>". All others are for the user.
    void KillSwitchGuard::obey(const QString &line) {
        const QString verb = line.section(u' ', 0, 0);
        const QString rest = line.section(u' ', 1);
        if (verb == u"READY") {
            if (m_isClosing || std::exchange(m_isReady, true)) return;
            m_patience.stop();
            emit ready();
        } else if (verb == u"WARN") {
            LOG_WARN("kill switch: " + rest);
            LogForUser(KillSwitch::tr("[Kill switch] Warning: %1").arg(rest));
        } else if (verb == u"ERROR" || verb == u"FAIL") {
            if (m_isClosing) return;
            close();
            emit failed({rest.section(u' ', 0, 0), rest.section(u' ', 1)});
        } else {
            tellUserOfGuard(line);
        }
    }

    void KillSwitchGuard::readOutput() {
        while (m_process.canReadLine()) {
            if (const QString line = QString::fromUtf8(m_process.readLine()).trimmed(); !line.isEmpty()) obey(line);
        }
    }

    void KillSwitchGuard::readErrors() {
        m_errorText += m_process.readAllStandardError();
        for (qsizetype end; (end = m_errorText.indexOf('\n')) >= 0; m_errorText.remove(0, end + 1)) {
            if (const QString line = QString::fromUtf8(m_errorText.first(end)).trimmed(); !line.isEmpty()) tellUserOfGuard(line);
        }
    }

    void KillSwitchGuard::onSilence() {
        const QString message = KillSwitch::tr("the kill switch did not respond within %1 seconds").arg(kGuardReadyMs / 1000);
        close();
        stopHard();
        emit failed({GuardFailure::kTimeout, message});
    }

    void KillSwitchGuard::onProcessError(QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            LOG_WARN(QStringLiteral("kill switch: guard process error %1: %2").arg(int(error)).arg(m_process.errorString()));
            return;
        }
        const QString message = KillSwitch::tr("could not start %1: %2").arg(m_process.program(), m_process.errorString());
        LOG_ERROR("kill switch: " + message);
        const bool isExpected = m_isClosing;
        expectEnd();
        deleteLater();
        if (!isExpected) emit failed({GuardFailure::kInternal, message});
    }

    void KillSwitchGuard::onFinished(int exitCode, QProcess::ExitStatus status) {
        // The last lines can explain the end, and the very last one may lack its line break.
        readOutput();
        if (const QString last = QString::fromUtf8(m_process.readAllStandardOutput()).trimmed(); !last.isEmpty()) obey(last);
        readErrors();
        if (const QString last = QString::fromUtf8(m_errorText).trimmed(); !last.isEmpty()) tellUserOfGuard(last);

        const bool hasCrashed = status == QProcess::CrashExit;
        const bool isExpected = m_isClosing;
        Logging::Write(isExpected ? Logging::Level::Info : Logging::Level::Error,
                       QStringLiteral("kill switch: guard %1 (code %2)").arg(hasCrashed ? "crashed" : "exited").arg(exitCode));
        expectEnd();
        deleteLater();
        if (isExpected) return;

        QString message;
        if (hasCrashed) {
            message = m_isReady ? KillSwitch::tr("the kill switch process crashed")
                                : KillSwitch::tr("the kill switch process crashed before it was ready");
        } else {
            message = (m_isReady ? KillSwitch::tr("the kill switch process exited with code %1")
                                 : KillSwitch::tr("the kill switch process exited with code %1 before it was ready")).arg(exitCode);
        }
        emit failed({GuardFailure::kCrash, message});
    }
}
