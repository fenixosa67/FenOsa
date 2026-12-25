// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/CoreProcess.h"

#include "include/base/App.h"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/sys/ChildGroup.h"
#include "include/sys/CoreElevation.hpp"
#include "include/sys/KillSwitch.hpp"
#include "include/sys/ServiceManager.hpp"

#include <QDeadlineTimer>

#include <algorithm>

namespace Engine {
    CoreProcess::CoreProcess(const QString &path, const QString &channel, bool isDebugging)
        : m_channel(channel), m_isDebugging(isDebugging) {
        setProgram(path);
    }

    void CoreProcess::launch() {
        {
            // Together, so that nobody can note the elevated core of the launch before for this one.
            const std::lock_guard lock(m_elevatedMutex);
            ++m_number;
            m_elevated = {};
        }
        m_hasNotStarted = false;

        auto environment = Sys::ServiceManager::ChildEnvironment();
        Sys::CoreElevation::ApplyEnvironment(environment);
        m_isElevated = environment.contains(QLatin1String(Sys::CoreElevation::kTaskEnv));
        environment.insert("FENOSA_CORE_SOCKET", m_channel);
        if (m_isDebugging) environment.insert("FENOSA_CORE_DEBUG", "1");
        // A panic then writes down what all goroutines were doing, and Windows keeps its report of the crash.
        environment.insert("GOTRACEBACK", "crash");
        // Xray finds geoip.dat and geosite.dat here. If they are missing, this is where a download puts them while it runs.
        environment.insert("XRAY_LOCATION_ASSET", AssetUpdates::GeoFolder());
        m_isInGuardGroup = Configs::Settings().kill_switch && !Sys::KillSwitch::instance()->identityUnsupported();
        const QString guardVariable = QStringLiteral("FENOSA_GUARD");
        if (m_isInGuardGroup) environment.insert(guardVariable, "1");
        else environment.remove(guardVariable); // that of whoever started FenOsa
        setProcessEnvironment(environment);
        Sys::ChildGroup::Prepare(this);
        start();
    }

    void CoreProcess::end(int waitMs) {
        constexpr int longestForElevatedMs = 10000;
        const QDeadlineTimer deadline(waitMs);
        Sys::ChildGroup::Kill(this);
        kill();
        waitForFinished(waitMs);
        // It ends with its stub, but a little later.
        waitForElevated(deadline.isForever() ? longestForElevatedMs : static_cast<int>(std::min<qint64>(deadline.remainingTime(), longestForElevatedMs)));
    }

    void CoreProcess::relaunch() {
        constexpr int waitMs = 500;
        constexpr int forElevatedMs = 5000; // or the two would fight for the Tun adapter and the ports
        m_isRelaunching = true;
        Sys::ChildGroup::Kill(this);
        kill();
        waitForFinished(waitMs);
        waitForElevated(forElevatedMs);
        launch();
        m_isRelaunching = false;
    }

    void CoreProcess::waitForElevated(int waitMs) const {
        Elevated elevated;
        {
            const std::lock_guard lock(m_elevatedMutex);
            elevated = m_elevated;
        }
        if (elevated.watch == nullptr || Sys::CoreElevation::WaitWatch(elevated.watch.get(), waitMs)) return;
        LOG_WARN(QStringLiteral("the elevated core (PID %1) still runs %2 ms after its stub was ended").arg(elevated.pid).arg(waitMs));
    }

    bool CoreProcess::noteElevatedPid(qint64 pid, quint64 launch) {
        if (pid <= 0 || pid == processId()) return false;
        const std::lock_guard lock(m_elevatedMutex);
        if (launch != m_number || pid == m_elevated.pid) return false;
        void *watch = Sys::CoreElevation::OpenWatch(pid);
        if (watch == nullptr) return false;
        m_elevated = {pid, std::shared_ptr<void>(watch, [](void *opened) { Sys::CoreElevation::CloseWatch(opened); })};
        return true;
    }

    qint64 CoreProcess::corePid() const {
        {
            const std::lock_guard lock(m_elevatedMutex);
            if (m_elevated.watch != nullptr && !Sys::CoreElevation::WaitWatch(m_elevated.watch.get(), 0)) return m_elevated.pid;
        }
        return processId();
    }
}
