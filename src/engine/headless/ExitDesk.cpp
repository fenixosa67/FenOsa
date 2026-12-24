// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ExitDesk.h"

#include "include/base/Log.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/BootHistory.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/startup/OpenFolder.h"

#include <QCoreApplication>
#include <QThread>

#include <utility>

namespace Headless {
    namespace {
        namespace ExitCode = Engine::ExitCode;
    } // namespace

    ExitDesk::ExitDesk(BootHistory &history, QObject *parent) : QObject(parent), m_history(history) {}

    bool ExitDesk::leaving() const {
        return m_code.has_value() || Fenosa::leaving();
    }

    bool ExitDesk::restarting() const {
        return m_code == ExitCode::Restart;
    }

    // ---- Requests ----

    void ExitDesk::request(int code, const QString &reason) {
        if (!QThread::isMainThread()) {
            QMetaObject::invokeMethod(this, [this, code, reason] { request(code, reason); }, Qt::QueuedConnection);
            return;
        }
        if (restarting() && code == ExitCode::Ok) return stopInsteadOfRestart(reason);
        if (leaving()) {
            const auto instead = m_code ? QStringLiteral("already exiting with %1").arg(*m_code) : QStringLiteral("a shutdown is already running");
            LOG_INFO(QStringLiteral("Exit %1 (%2) ignored: %3.").arg(QString::number(code), reason, instead));
            return;
        }
        m_code = code;
        m_reason = reason;
        if (m_loopRuns) carryOutLater();
    }

    void ExitDesk::stopInsteadOfRestart(const QString &reason) {
        m_code = ExitCode::Ok;
        m_reason = reason;
        if (!m_settled) return;
        m_history.noteExit(ExitCode::Ok, reason);
        LOG_INFO(QStringLiteral("EXIT %1: %2 (instead of the restart in progress)").arg(ExitCode::Ok).arg(reason));
    }

    void ExitDesk::stop(const QString &source) {
        if (!leaving() || restarting()) return request(ExitCode::Ok, source);
        if (Fenosa::leaving()) return killCore(source);
        // The exit is still in the queue of the main loop. This request goes behind it, once.
        if (std::exchange(m_stopWaits, true)) return;
        QMetaObject::invokeMethod(this, [this, source] { stop(source); }, Qt::QueuedConnection);
    }

    void ExitDesk::stopFast(const QString &source) {
        const bool first = !leaving();
        stop(source);
        if (first) QMetaObject::invokeMethod(this, [this, source] { stop(source); }, Qt::QueuedConnection);
    }

    void ExitDesk::killCore(const QString &source) {
        if (std::exchange(m_coreKilled, true)) {
            LOG_INFO(QStringLiteral("%1 ignored: the core is already being killed.").arg(source));
            return;
        }
        LOG_WARN(QStringLiteral("%1: second signal: killing the core").arg(source));
        if (const auto *engine = Engine::host()) engine->supervisor()->killForExit();
    }

    // ---- The end ----

    void ExitDesk::loopRuns() {
        m_loopRuns = true;
        if (m_code) carryOutLater();
    }

    void ExitDesk::carryOutLater() {
        if (std::exchange(m_queued, true)) return;
        QMetaObject::invokeMethod(this, &ExitDesk::carryOut, Qt::QueuedConnection);
    }

    void ExitDesk::carryOut() {
        if (m_settled) return;
        if (Fenosa::leaving()) {
            LOG_INFO(QStringLiteral("Exit %1 (%2) dropped: a shutdown is already running.").arg(*m_code).arg(m_reason));
            return;
        }
        settle();
        // exit() would end every loop that the engine waits in, so it comes last. By then a stop may have replaced the restart.
        if (auto *engine = Engine::host()) engine->shutdown(false);
        QCoreApplication::exit(*m_code);
    }

    void ExitDesk::settle() {
        m_settled = true;
        m_history.noteExit(*m_code, m_reason);
        const auto line = QStringLiteral("EXIT %1: %2").arg(*m_code).arg(m_reason);
        if (*m_code == ExitCode::Ok || restarting()) {
            LOG_INFO(line);
        } else {
            LOG_WARN(line);
        }
    }

    void ExitDesk::leaveAtOnce(const QString &reason) {
        request(ExitCode::Ok, reason);
        // Without a code the engine is already being taken down for somebody else.
        if (m_code && !m_settled && !Fenosa::leaving()) settle();
    }

    void ExitDesk::noteFailedRestart(const QString &why) {
        // A stop that came during the restart has already been written down.
        if (m_code == ExitCode::Ok) return;
        m_history.noteExit(ExitCode::Restart, QStringLiteral("exec restart refused: ") + why);
    }
} // namespace Headless
