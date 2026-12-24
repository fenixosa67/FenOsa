// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ServiceManager.hpp"

#include "include/sys/windows/Handles.h"
#include "include/sys/windows/StopRequests.h"
#include "include/sys/windows/Trust.h"

#include <atomic>
#include <mutex>
#include <string>
#include <utility>

// FenOsa as a service: the Service Control Manager (SCM) starts it with --service, asks it to stop and shows its status.
namespace Sys::ServiceManager {
    namespace {
        constexpr DWORD understoodControls = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_PRESHUTDOWN | SERVICE_ACCEPT_SHUTDOWN;
        // How long the SCM waits for the next sign of life while the service starts or stops.
        constexpr DWORD startPatienceMs = 30'000;
        constexpr DWORD stopPatienceMs = 10'000;
        constexpr qint64 shortestPatienceMs = 1'000;
        constexpr qint64 longestPatienceMs = 10 * 60 * 1'000;
        // Signs of life during a stop. After the limit the SCM may think what it likes: such a stop hangs.
        constexpr DWORD signEveryMs = 2'000;
        constexpr ULONGLONG signsForMs = 45'000;
        // What Windows shall give the service when the computer is shut down.
        constexpr DWORD shutdownTimeMs = 45'000;

        // The status that the SCM sees. Any thread may change it; each change is reported before the next one can happen.
        class ServiceStatus {
        public:
            // The handler may be called before this returns; it has to wait then.
            bool begin(const std::wstring &service, LPHANDLER_FUNCTION_EX handler) {
                const std::lock_guard lock(m_mutex);
                m_handle = RegisterServiceCtrlHandlerExW(service.c_str(), handler, nullptr);
                if (m_handle == nullptr) return false;
                m_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
                m_status.dwControlsAccepted = understoodControls;
                report(SERVICE_START_PENDING, 1, startPatienceMs);
                return true;
            }

            void keepStarting(DWORD patienceMs) {
                const std::lock_guard lock(m_mutex);
                if (is(SERVICE_START_PENDING)) report(SERVICE_START_PENDING, m_status.dwCheckPoint + 1, patienceMs);
            }

            // Not after a stop has begun: that would call it off.
            void run() {
                const std::lock_guard lock(m_mutex);
                if (is(SERVICE_START_PENDING)) report(SERVICE_RUNNING, 0, 0);
            }

            void stop() {
                const std::lock_guard lock(m_mutex);
                beginStop();
            }

            // The SCM wants the stop. Returns whether this is the first time.
            bool stopOnRequest() {
                const std::lock_guard lock(m_mutex);
                beginStop();
                return !std::exchange(m_stopRequested, true);
            }

            void end(DWORD exitCode) {
                SERVICE_STATUS last;
                {
                    const std::lock_guard lock(m_mutex);
                    if (!isLive()) return;
                    m_ended = true;
                    const DWORD code = m_stopRequested ? 0 : exitCode;
                    m_status.dwCurrentState = SERVICE_STOPPED;
                    m_status.dwControlsAccepted = 0;
                    m_status.dwWin32ExitCode = code == 0 ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR;
                    m_status.dwServiceSpecificExitCode = code;
                    m_status.dwCheckPoint = 0;
                    m_status.dwWaitHint = 0;
                    last = m_status;
                }
                // Nothing can follow it any more. The process may end within this call, so it holds no lock.
                SetServiceStatus(m_handle, &last);
            }

        private:
            [[nodiscard]] bool isLive() const { return m_handle != nullptr && !m_ended; }
            [[nodiscard]] bool is(DWORD state) const { return isLive() && m_status.dwCurrentState == state; }

            void report(DWORD state, DWORD step, DWORD patienceMs) {
                m_status.dwCurrentState = state;
                m_status.dwCheckPoint = step;
                m_status.dwWaitHint = patienceMs;
                SetServiceStatus(m_handle, &m_status);
            }

            void beginStop() {
                if (!isLive() || is(SERVICE_STOP_PENDING)) return;
                report(SERVICE_STOP_PENDING, 1, stopPatienceMs);
                // The main thread may be waiting for the core to end, so the signs of life come from a thread of their own.
                const Win::Handle thread(CreateThread(nullptr, 0, giveSigns, this, 0, nullptr));
            }

            bool giveSign() {
                const std::lock_guard lock(m_mutex);
                if (!is(SERVICE_STOP_PENDING)) return false;
                report(SERVICE_STOP_PENDING, m_status.dwCheckPoint + 1, m_status.dwWaitHint);
                return true;
            }

            static DWORD WINAPI giveSigns(LPVOID status) {
                const ULONGLONG start = GetTickCount64();
                do {
                    Sleep(signEveryMs);
                } while (GetTickCount64() - start <= signsForMs && static_cast<ServiceStatus *>(status)->giveSign());
                return 0;
            }

            std::mutex m_mutex;
            SERVICE_STATUS_HANDLE m_handle = nullptr;
            SERVICE_STATUS m_status{};
            bool m_stopRequested = false;
            bool m_ended = false;
        };

        // Never destroyed: threads of Windows may still come here while the process ends.
        ServiceStatus &serviceStatus() {
            static auto &status = *new ServiceStatus;
            return status;
        }

        struct ServiceStart {
            Win::Handle done;
            // Written before `done` is set.
            std::wstring name;
            QString shutdownTime;
            std::atomic<bool> worked = false;
        };

        ServiceStart &serviceStart() {
            static auto &start = *new ServiceStart;
            return start;
        }

        std::atomic<bool> startedAsService = false;

        DWORD WINAPI onServiceControl(DWORD control, DWORD, LPVOID, LPVOID) {
            const bool isShutdown = control == SERVICE_CONTROL_PRESHUTDOWN || control == SERVICE_CONTROL_SHUTDOWN;
            if (control == SERVICE_CONTROL_INTERROGATE) return NO_ERROR;
            if (control != SERVICE_CONTROL_STOP && !isShutdown) return ERROR_CALL_NOT_IMPLEMENTED;
            if (serviceStatus().stopOnRequest()) {
                requestStop(StopKind::Graceful, isShutdown ? QStringLiteral("the Service Control Manager (system shutdown)")
                                                           : QStringLiteral("the Service Control Manager (stop)"));
            }
            return NO_ERROR;
        }

        // Asks for more time at a shutdown, unless the service has enough already. Returns what came of it, for the log.
        QString extendShutdownTime(const std::wstring &name) {
            const auto unchanged = [] { return QStringLiteral("unchanged: %1").arg(Trust::errorText(GetLastError())); };
            const Win::Service manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (!manager) return unchanged();
            const Win::Service service(OpenServiceW(manager.get(), name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG));
            if (!service) return unchanged();
            SERVICE_PRESHUTDOWN_INFO info{};
            DWORD size = 0;
            const bool known = QueryServiceConfig2W(service.get(), SERVICE_CONFIG_PRESHUTDOWN_INFO, reinterpret_cast<LPBYTE>(&info),
                                                    sizeof(info), &size);
            if (known && info.dwPreshutdownTimeout >= shutdownTimeMs) return QStringLiteral("%1 s").arg(info.dwPreshutdownTimeout / 1'000);
            info.dwPreshutdownTimeout = shutdownTimeMs;
            if (!ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_PRESHUTDOWN_INFO, &info)) return unchanged();
            return QStringLiteral("raised to %1 s").arg(shutdownTimeMs / 1'000);
        }

        // The SCM calls this in a thread of its own. The service goes on after it returns.
        void WINAPI serviceMain(DWORD count, LPWSTR *arguments) {
            auto &start = serviceStart();
            if (count > 0 && arguments != nullptr && arguments[0] != nullptr) start.name = arguments[0];
            if (serviceStatus().begin(start.name, onServiceControl)) {
                start.shutdownTime = extendShutdownTime(start.name);
                start.worked = true;
            }
            SetEvent(start.done.get());
        }

        DWORD WINAPI talkToScm(LPVOID) {
            // The name does not matter for a process with one service.
            wchar_t noName[] = L"";
            const SERVICE_TABLE_ENTRYW services[] = {{noName, serviceMain}, {nullptr, nullptr}};
            // Returns when the service has stopped, or at once when the SCM has not started this process.
            StartServiceCtrlDispatcherW(services);
            SetEvent(serviceStart().done.get());
            return 0;
        }

        bool startService(int waitMs) {
            auto &start = serviceStart();
            start.done.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
            if (!start.done) return false;
            const Win::Handle thread(CreateThread(nullptr, 0, talkToScm, nullptr, 0, nullptr));
            if (!thread) return false;
            WaitForSingleObject(start.done.get(), DWORD(qMax(0, waitMs)));
            return start.worked;
        }
    }

    bool StartServiceDispatcher(int waitMs) {
        // Windows allows it only once in a process.
        static const bool worked = startService(waitMs);
        startedAsService = worked;
        return worked;
    }

    bool IsService() {
        return startedAsService;
    }

    QString serviceDescription() {
        if (!IsService()) return {};
        const auto &start = serviceStart();
        return QStringLiteral("\"%1\"; preshutdown timeout %2").arg(QString::fromStdWString(start.name), start.shutdownTime);
    }

    bool NotifyEnabled() {
        return IsService();
    }

    void NotifyReady(const QString &) {
        serviceStatus().run();
    }

    // The SCM shows no texts.
    void NotifyStatus(const QString &) {}

    void NotifyStopping(const QString &) {
        serviceStatus().stop();
    }

    // A service never restarts in place: it ends, and its recovery actions start it again.
    void NotifyReloading(const QString &) {
        serviceStatus().stop();
    }

    void NotifyExtendTimeout(qint64 usec) {
        if (usec > 0) serviceStatus().keepStarting(DWORD(qBound(shortestPatienceMs, usec / 1'000, longestPatienceMs)));
    }

    void NotifyStartProgress() {
        serviceStatus().keepStarting(startPatienceMs);
    }

    void NotifyStopped(int exitCode) {
        serviceStatus().end(DWORD(exitCode));
    }

    // A watchdog is something that only systemd has.
    qint64 WatchdogUsec() { return 0; }
    void NotifyWatchdog() {}
}
