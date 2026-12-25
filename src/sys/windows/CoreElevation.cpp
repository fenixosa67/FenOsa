// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/CoreElevation.hpp"

#include "3rdparty/WinCommander.hpp"
#include "include/base/Log.h"
#include "include/base/Threads.h"
#include "include/session/Core.h"
#include "include/sys/windows/Account.h"
#include "include/sys/windows/CoreGrant.h"
#include "include/sys/windows/Handles.h"
#include "include/sys/windows/guihelper.h"

#include <QCoreApplication>
#include <QDir>
#include <QPointer>
#include <QProcess>
#include <QStringList>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

namespace Sys::CoreElevation {
    namespace {
        // The installer calls the helper too, with "uninstall", so these words stay as they are.
        constexpr std::string_view helperMode = "--elevated-helper";
        constexpr QLatin1StringView giveOrder{"grant"};
        constexpr QLatin1StringView takeOrder{"revoke"};
        constexpr QLatin1StringView uninstallOrder{"uninstall"};

        constexpr int declinedByUser = -1;

        std::mutex knownStatusMutex;
        std::optional<Status> knownStatus;
        std::atomic<bool> grantedCoreLacksRights = false;

        CoreGrant::Place ownPlace() {
            return CoreGrant::placeFor(QCoreApplication::applicationFilePath(), Core::ProgramPath(), Account::sid());
        }

        // UAC, then the helper. Waits until it has ended.
        int askHelper(const QStringList &order) {
            // Programs that hook into the shell take part in this, and those need COM.
            const Win::ComThread com;
            const uint code = WinCommander::runProcessElevated(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                                                               QStringList{QString::fromLatin1(helperMode)} + order,
                                                               QCoreApplication::applicationDirPath(), WinCommander::ShowHide, true);
            return static_cast<int>(code);
        }

        // Arguments go in quotation marks, and a backslash at the end would take the closing one away.
        QString asArgument(const QString &folder) {
            QString path = QDir::toNativeSeparators(folder);
            while (path.endsWith(u'\\')) path.chop(1);
            return path;
        }

        // The uninstaller runs with or without administrator rights, and must not ask for them if there is nothing to remove.
        int uninstallGrant() {
            if (Account::sid().isEmpty()) return HelperOk;
            const CoreGrant::Place place = ownPlace();
            if (CoreGrant::leavesNoTrace(place)) return HelperOk;
            if (Account::elevated()) return CoreGrant::take(place);
            const int code = askHelper({takeOrder, place.sid});
            return code == declinedByUser ? HelperNotElevated : code;
        }

        void onWorker(int (*work)(), QObject *context, std::function<void(int)> done) {
            runOnNewThread([work, context = QPointer(context), done = std::move(done)] {
                const int code = work();
                // By way of the main thread: the context usually lives there, and cannot vanish between the question and the call.
                runOnUiThread([context, done, code] {
                    if (context) QMetaObject::invokeMethod(context.data(), [done, code] { done(code); });
                });
            });
        }

        struct ResultWords {
            int code;
            const char *text;
        };

        constexpr ResultWords resultWords[] = {
            {declinedByUser, QT_TRANSLATE_NOOP("Sys::CoreElevation", "The Windows administrator prompt was declined or could not be shown.")},
            {HelperOk, QT_TRANSLATE_NOOP("Sys::CoreElevation", "Done.")},
            {HelperNotElevated, QT_TRANSLATE_NOOP("Sys::CoreElevation", "The helper did not receive administrator rights.")},
            {HelperWrongUser,
             QT_TRANSLATE_NOOP("Sys::CoreElevation",
                               "Windows asked for a different administrator account; the grant must come from your own account.")},
            {HelperBadArguments, QT_TRANSLATE_NOOP("Sys::CoreElevation", "The helper was started with invalid arguments.")},
            {HelperCopyFailed, QT_TRANSLATE_NOOP("Sys::CoreElevation", "Could not copy FenoCore into its protected folder.")},
            {HelperTaskFailed,
             QT_TRANSLATE_NOOP("Sys::CoreElevation", "Could not register the scheduled task that starts FenoCore as administrator.")},
            {HelperRemoveFailed,
             QT_TRANSLATE_NOOP("Sys::CoreElevation", "Could not remove the scheduled task or the protected copy of FenoCore.")},
        };
    }

    Status CurrentStatus() {
        const std::scoped_lock lock(knownStatusMutex);
        if (!knownStatus) knownStatus = CoreGrant::look(ownPlace());
        return *knownStatus;
    }

    void Invalidate() {
        const std::scoped_lock lock(knownStatusMutex);
        knownStatus.reset();
    }

    bool CanGrant() {
        return Account::canBeElevated() && !Windows_IsInAdmin();
    }

    void Renew() {
        if (CurrentStatus() != Status::Stale || !CanGrant()) return;
        const CoreGrant::Place place = ownPlace();
        if (!CoreGrant::canRenew(place)) return;
        constexpr int limitMs = 30000;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QString::fromLatin1(kTaskEnv), u'\\' + place.task);
        // The new core runs the task; that starts the old copy, which has the rights.
        QProcess core;
        core.setProcessEnvironment(environment);
        core.setProcessChannelMode(QProcess::MergedChannels);
        core.start(place.core, {QStringLiteral("--renew")});
        if (!core.waitForFinished(limitMs)) {
            core.kill();
            core.waitForFinished(1000);
        }
        LOG_INFO(QStringLiteral("rights for the new core: ") + QString::fromUtf8(core.readAll()).trimmed());
        Invalidate();
    }

    void ApplyEnvironment(QProcessEnvironment &env) {
        const auto variable = QString::fromLatin1(kTaskEnv);
        env.remove(variable);
        if (!Windows_IsInAdmin() && CurrentStatus() == Status::Granted) env.insert(variable, u'\\' + ownPlace().task);
    }

    void NoteCoreReport(bool throughGrant, bool privileged) {
        grantedCoreLacksRights = throughGrant && !privileged;
    }

    bool GrantIneffective() {
        return grantedCoreLacksRights && CurrentStatus() == Status::Granted;
    }

    int Grant() {
        const int code = askHelper({giveOrder, Account::sid(), asArgument(Logging::CrashDir())});
        if (code == HelperOk) grantedCoreLacksRights = false;
        Invalidate();
        return code;
    }

    int Revoke() {
        const int code = askHelper({takeOrder, Account::sid()});
        Invalidate();
        return code;
    }

    void GrantAsync(QObject *context, std::function<void(int code)> done) {
        onWorker(Grant, context, std::move(done));
    }

    void RevokeAsync(QObject *context, std::function<void(int code)> done) {
        onWorker(Revoke, context, std::move(done));
    }

    QString ResultText(int code) {
        const auto *known = std::ranges::find(resultWords, code, &ResultWords::code);
        if (known != std::end(resultWords)) return QCoreApplication::translate("Sys::CoreElevation", known->text);
        return QCoreApplication::translate("Sys::CoreElevation", "The helper failed with exit code 0x%1.")
            .arg(QString::number(static_cast<quint32>(code), 16).toUpper());
    }

    bool IsHelperInvocation(int argc, char *argv[]) {
        return argc >= 2 && argv != nullptr && argv[1] != nullptr && argv[1] == helperMode;
    }

    int RunHelper(int argc, char *argv[]) {
        // Nobody sees this process: with an error message on the screen it would wait forever, and FenOsa with it.
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        const QCoreApplication app(argc, argv);
        const QStringList arguments = QCoreApplication::arguments().mid(2);
        const QString order = arguments.value(0);
        if (order == uninstallOrder) return arguments.size() == 1 ? uninstallGrant() : HelperBadArguments;

        if ((order != giveOrder && order != takeOrder) || arguments.size() < 2) return HelperBadArguments;
        if (!Account::elevated()) return HelperNotElevated;
        // With the password of another administrator typed into the prompt, this process runs as that person.
        const QString &wanted = arguments.at(1);
        if (wanted.isEmpty() || wanted.compare(Account::sid(), Qt::CaseInsensitive) != 0) return HelperWrongUser;

        const CoreGrant::Place place = ownPlace();
        return order == giveOrder ? CoreGrant::give(place, arguments.value(2)) : CoreGrant::take(place);
    }

    void *OpenWatch(qint64 pid) {
        return pid > 0 ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)) : nullptr;
    }

    bool WaitWatch(void *watch, int waitMs) {
        return watch == nullptr || WaitForSingleObject(watch, static_cast<DWORD>(std::max(waitMs, 0))) != WAIT_TIMEOUT;
    }

    void CloseWatch(void *watch) {
        if (watch != nullptr) CloseHandle(watch);
    }
}
