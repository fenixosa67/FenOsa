// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Runtime.h"

#include "include/base/App.h"
#include "include/base/Log.h"
#include "include/base/UserLog.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ApiListener.h"
#include "include/engine/headless/BootResume.h"
#include "include/engine/headless/CoreWatch.h"
#include "include/engine/headless/ServiceLink.h"
#include "include/engine/headless/Status.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/startup/OpenFolder.h"

#include <QCoreApplication>
#include <QTimer>

#include <chrono>

namespace Headless {
    namespace {
        Runtime *theRuntime = nullptr;

        // A start that takes longer than this is worth a line in the log.
        constexpr std::chrono::seconds usualStart{20};
    } // namespace

    Runtime::Runtime(Engine::EngineHost *engine, const ApiListener &api, const QString &configFolder, qint64 bootMs, bool restartsInPlace)
        : m_engine(engine), m_api(api), m_bootMs(bootMs), m_history(configFolder), m_exits(m_history),
          // First of all: the others may want to know what has been reached.
          m_status(new Status(engine, bootMs, this)) {
        connect(m_status, &Status::becameReady, this, [this] {
            LOG_INFO(QStringLiteral("Ready %1 ms after launch: %2").arg(QString::number(MonotonicMs() - m_bootMs), m_status->line()));
        });
        m_service = new ServiceLink(m_status, engine->exitController(),
                                    [this, restartsInPlace] { return restartsInPlace && m_exits.restarting(); }, this);
        m_resume = new BootResume(engine, m_history, m_exits, this);
        m_core = new CoreWatch(engine, m_status, m_history, m_exits, m_resume, this);
        theRuntime = this;
    }

    Runtime::~Runtime() {
        theRuntime = nullptr;
        // The engine must not ask a policy that is gone.
        m_engine->detachFrontEnd();
    }

    Runtime *Runtime::current() {
        return theRuntime;
    }

    void Runtime::requestExit(int code, const QString &reason) {
        if (theRuntime != nullptr) return theRuntime->m_exits.request(code, reason);
        // exit() would cut short whatever a shutdown that is already running waits for.
        if (Fenosa::leaving()) return;
        LogForUser(code == Engine::ExitCode::Restart ? QStringLiteral("Exiting to be restarted.") : QStringLiteral("Exiting."));
        if (auto *engine = Engine::host()) engine->shutdown(false);
        QCoreApplication::exit(code);
    }

    Engine::EngineHost::BootStart Runtime::beginBoot(bool resume) {
        m_history.beginBoot();
        if (m_history.staysUp()) CoreWatch::announceStayingUp(m_history.shakyBoots());
        return m_resume->choose(resume);
    }

    void Runtime::beforeLoop() {
        QMetaObject::invokeMethod(&m_exits, &ExitDesk::loopRuns, Qt::QueuedConnection);
        QTimer::singleShot(usualStart, this, [this] {
            if (m_status->ready() || m_exits.leaving()) return;
            LOG_WARN(QStringLiteral("Not ready after %1 s; waiting for: %2")
                         .arg(QString::number(usualStart.count()), m_status->missing().join(QStringLiteral(", "))));
        });
        m_service->start();
        m_core->start();
    }

    QJsonObject Runtime::health() const {
        if (!m_exits.isLoopRunning()) return Status::healthOfStart(m_bootMs);
        auto answer = m_engine->statusJson();
        const auto ours = m_status->health();
        for (auto field = ours.begin(); field != ours.end(); ++field) answer.insert(field.key(), field.value());
        const auto last = m_history.previousExit();
        answer.insert(QStringLiteral("previous_exit"), last.isEmpty() ? QJsonValue() : QJsonValue(last));
        answer.insert(QStringLiteral("api"), m_api.status());
        // "tun" is what the user wants. This is what the running configuration has.
        answer.insert(QStringLiteral("tun_running"), m_engine->runningTun());
        return answer;
    }
} // namespace Headless
