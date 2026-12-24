// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/StopRequests.h"

#include "include/base/Log.h"
#include "include/sys/windows/Handles.h"
#include "include/sys/windows/Trust.h"

#include <QCoreApplication>
#include <QStringList>

#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

// All the ways in which Windows asks a program without a window to stop.
namespace Sys::ServiceManager {
    namespace {
        // The way of the requests from any thread to the handler on the main thread.
        class StopQueue {
        public:
            // Main thread only.
            std::function<void(StopKind)> handler;

            void add(StopKind kind, const QString &source) {
                const std::lock_guard lock(m_mutex);
                if (m_phase == Phase::Open) return deliver({kind, source});
                // More than a few say nothing new.
                if (m_phase == Phase::Holding && m_held.size() < mostHeld) m_held.push_back({kind, source});
            }

            // Returns false when it was open before, or is over.
            bool open() {
                const std::lock_guard lock(m_mutex);
                if (m_phase != Phase::Holding) return false;
                m_phase = Phase::Open;
                for (const auto &request : std::exchange(m_held, {})) deliver(request);
                return true;
            }

            // The app object goes away soon, and nothing may be sent to it any more.
            void close() {
                const std::lock_guard lock(m_mutex);
                m_phase = Phase::Closed;
            }

        private:
            enum class Phase { Holding, Open, Closed };
            struct Request {
                StopKind kind;
                QString source;
            };
            static constexpr size_t mostHeld = 4;

            // Under the lock: so the app object cannot go away in between.
            void deliver(const Request &request) {
                QMetaObject::invokeMethod(QCoreApplication::instance(), [this, request] { hand(request); }, Qt::QueuedConnection);
            }

            void hand(const Request &request) const {
                const auto how = request.kind == StopKind::Fast ? QStringLiteral(" (fast)") : QString();
                LOG_INFO(QStringLiteral("Stop request%1: %2.").arg(how, request.source));
                // A copy: the handler may set another one.
                if (const auto current = handler) current(request.kind);
            }

            std::mutex m_mutex;
            Phase m_phase = Phase::Holding;
            std::vector<Request> m_held;
        };

        // Never destroyed: threads of Windows may still come here while the process ends.
        StopQueue &stopQueue() {
            static auto &queue = *new StopQueue;
            return queue;
        }

        // Windows ends the process about five seconds after it has told of the end, or as soon as the handler returns.
        constexpr DWORD longestFarewellMs = 4'500;

        HANDLE farewellDone() {
            static const HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            return event;
        }

        BOOL stopByKey(const QString &key) {
            static std::atomic<int> times = 0;
            if (times++ == 0) requestStop(StopKind::Graceful, key);
            else requestStop(StopKind::Fast, key + QStringLiteral(" again"));
            return TRUE;
        }

        BOOL stopBeforeEnd(const QString &source) {
            requestStop(StopKind::Graceful, source);
            WaitForSingleObject(farewellDone(), longestFarewellMs);
            return TRUE;
        }

        // Windows calls it in a new thread each time.
        BOOL WINAPI onConsoleEvent(DWORD event) {
            switch (event) {
                case CTRL_C_EVENT: return stopByKey(QStringLiteral("Ctrl+C"));
                case CTRL_BREAK_EVENT: return stopByKey(QStringLiteral("Ctrl+Break"));
                case CTRL_CLOSE_EVENT: return stopBeforeEnd(QStringLiteral("the console window was closed"));
                case CTRL_LOGOFF_EVENT: return stopBeforeEnd(QStringLiteral("the user is logging off"));
                case CTRL_SHUTDOWN_EVENT: return stopBeforeEnd(QStringLiteral("the system is shutting down"));
                default: return FALSE;
            }
        }

        std::function<void()> whenSessionEnds;

        // Main thread: Qt's event loop serves this window as well.
        LRESULT CALLBACK onWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
            switch (message) {
                case WM_CLOSE:
                    requestStop(StopKind::Graceful, QStringLiteral("WM_CLOSE (taskkill without /F)"));
                    return 0;
                case WM_QUERYENDSESSION:
                    return TRUE;
                case WM_ENDSESSION:
                    // Zero: somebody else has stopped the end of the session.
                    if (wParam == 0) return 0;
                    LOG_INFO(QStringLiteral("Stop request: the Windows session is ending."));
                    // Right here: Windows may end the process as soon as this returns.
                    if (const auto current = whenSessionEnds) current();
                    return 0;
                default:
                    return DefWindowProcW(window, message, wParam, lParam);
            }
        }

        // What did not work, until there is a log to write it to.
        QStringList setupProblems;

        void noteProblem(const QString &message) {
            setupProblems << message.arg(Trust::errorText(GetLastError()));
        }

        // A real window that is never shown. Windows sends the end of the session, and taskkill its WM_CLOSE, only to windows of the
        // top level, not to those that merely take messages.
        void openHiddenWindow() {
            constexpr auto className = L"FenOsaHeadlessWindow";
            WNDCLASSEXW kind{};
            kind.cbSize = sizeof(kind);
            kind.lpfnWndProc = onWindowMessage;
            kind.hInstance = GetModuleHandleW(nullptr);
            kind.lpszClassName = className;
            if (RegisterClassExW(&kind) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
                return noteProblem(QStringLiteral("Could not register the shutdown window class: %1"));
            }
            if (CreateWindowExW(0, className, L"FenOsa headless", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, kind.hInstance, nullptr) == nullptr) {
                noteProblem(QStringLiteral("Could not create the shutdown window (taskkill and session end will not stop FenOsa cleanly): %1"));
            }
        }
    }

    void requestStop(StopKind kind, const QString &source) {
        stopQueue().add(kind, source);
    }

    void SetStopHandler(std::function<void(StopKind)> handler) {
        stopQueue().handler = std::move(handler);
    }

    void ArmStopHandler() {
        auto *app = QCoreApplication::instance();
        if (app == nullptr) return;
        for (const auto &problem : std::exchange(setupProblems, {})) LOG_WARN(problem);
        if (const auto service = serviceDescription(); !service.isEmpty()) {
            LOG_INFO(QStringLiteral("[Service] Running under the Service Control Manager as %1.").arg(service));
        }
        if (!stopQueue().open()) return;
        QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] { stopQueue().close(); }, Qt::DirectConnection);
    }

    void InstallShutdownSignals(std::function<void()> sessionEnd) {
        static bool installed = false;
        if (IsService() || std::exchange(installed, true)) return;
        whenSessionEnds = std::move(sessionEnd);
        // Now, not at the moment when it is needed.
        if (farewellDone() == nullptr) noteProblem(QStringLiteral("Could not create the shutdown event: %1"));
        const bool hasConsole = GetConsoleCP() != 0;
        if (hasConsole && !SetConsoleCtrlHandler(onConsoleEvent, TRUE)) {
            noteProblem(QStringLiteral("Could not install the console control handler: %1"));
        }
        openHiddenWindow();
    }

    void SignalShutdownComplete() {
        if (farewellDone() != nullptr) SetEvent(farewellDone());
    }
}
