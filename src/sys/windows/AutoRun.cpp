// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/AutoRun.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#include "3rdparty/WinCommander.hpp"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/sys/CoreElevation.hpp"
#include "include/sys/windows/Account.h"
#include "include/sys/windows/TaskScheduler.h"
#include "include/sys/windows/guihelper.h"

#include <windows.h>

namespace {
    using Sys::Tasks::Existing;

    // The tasks of one FenOsa.exe. Several portable copies and several users each have their own.
    struct AutoRunTasks {
        QString program;
        QString own;
        QString anyUser; // of older versions: it fired at everybody's logon and knew only the program

        explicit AutoRunTasks(const QString &exe) : program(QDir::toNativeSeparators(exe)) {
            const QString path = QDir::cleanPath(exe).toLower();
            own = named(path + u'|' + Sys::Account::sid());
            anyUser = named(path);
        }

        [[nodiscard]] QString xml(bool administrator) const {
            return Sys::Tasks::Description{.kind = Sys::Tasks::Kind::AutoRun, .author = Sys::Account::name(), .userSid = Sys::Account::sid(),
                                           .administrator = administrator, .program = program}.xml();
        }

    private:
        static QString named(const QString &seed) {
            const auto hash = QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Md5).toHex();
            return QStringLiteral("FenOsa AutoRun ") + QString::fromLatin1(hash.first(8));
        }
    };

    AutoRunTasks autoRunTasks() { return AutoRunTasks(QCoreApplication::applicationFilePath()); }

    // Not when the core gets its rights by itself: then the program needs none.
    bool autoRunAsAdministrator() {
        return Windows_IsInAdmin() && !Configs::Settings().disable_run_admin
            && Sys::CoreElevation::CurrentStatus() != Sys::CoreElevation::Status::Granted;
    }

    enum class TaskRepair { None, Rewrite, TakeOver };

    // A priority above the normal one is somebody's own choice; 7 is what tasks of old versions have. A task that is switched off
    // stays as it is: writing it anew would switch it on.
    TaskRepair autoRunRepair(const std::optional<Existing> &own, const std::optional<Existing> &anyUser, bool administrator, const QString &user) {
        if (anyUser && anyUser->startsAtLogon && anyUser->author.compare(user, Qt::CaseInsensitive) == 0) return TaskRepair::TakeOver;
        if (!own || !own->startsAtLogon || !own->administrator || !own->priority) return TaskRepair::None;
        return *own->administrator != administrator || *own->priority > 6 ? TaskRepair::Rewrite : TaskRepair::None;
    }

    // Returns what went wrong.
    QString repairAutoRun(const AutoRunTasks &tasks, bool administrator) {
        const Sys::Tasks::Folder folder;
        if (!folder.opened().ok()) return {};
        const auto repair = autoRunRepair(folder.read(tasks.own), folder.read(tasks.anyUser), administrator, Sys::Account::name());
        if (repair == TaskRepair::None) return {};
        if (const auto saved = folder.save(tasks.own, tasks.xml(administrator)); !saved.ok()) {
            return QStringLiteral("refreshing %1 failed: %2").arg(tasks.own, saved.text());
        }
        if (repair == TaskRepair::Rewrite) return {};
        const auto removed = folder.remove(tasks.anyUser);
        if (removed.ok()) return {};
        // Two tasks would start the program twice.
        folder.remove(tasks.own);
        return QStringLiteral("keeping any-user task %1: %2").arg(tasks.anyUser, removed.text());
    }

    // A task made with administrator rights may refuse its own user. Windows asks for them then: the user has just switched it off.
    void removeAsAdministrator(const QString &task) {
        wchar_t folder[MAX_PATH];
        const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return;
        WinCommander::runProcessElevated(QString::fromWCharArray(folder, length) + QStringLiteral("\\schtasks.exe"),
                                         {QStringLiteral("/delete"), QStringLiteral("/tn"), task, QStringLiteral("/f")}, {},
                                         WinCommander::ShowHide, true);
    }

    // Returns what went wrong.
    QString removeAutoRun(const Sys::Tasks::Folder &folder, const QString &task) {
        if (!folder.contains(task)) return {};
        const auto removed = folder.remove(task);
        if (removed.ok()) return {};
        if (removed.denied()) {
            removeAsAdministrator(task);
            if (!folder.contains(task)) return {};
        }
        return removed.text();
    }

    QString switchAutoRun(bool enable) {
        const Sys::Tasks::Folder folder;
        if (!folder.opened().ok()) return folder.opened().text();
        const auto tasks = autoRunTasks();
        if (enable) {
            const auto saved = folder.save(tasks.own, tasks.xml(autoRunAsAdministrator()));
            return saved.ok() ? QString() : saved.text();
        }
        const auto problem = removeAutoRun(folder, tasks.own);
        return problem.isEmpty() ? removeAutoRun(folder, tasks.anyUser) : problem;
    }
}

bool AutoRun_IsEnabled() {
    const Sys::Tasks::Folder folder;
    if (!folder.opened().ok()) return false;
    const auto works = [&folder](const QString &name) {
        const auto task = folder.read(name);
        return task && task->startsAtLogon;
    };
    const auto tasks = autoRunTasks();
    return works(tasks.own) || works(tasks.anyUser);
}

bool AutoRun_SetEnabled(bool enable, QString *error) {
    const auto problem = switchAutoRun(enable);
    if (problem.isEmpty()) return true;
    LOG_WARN(QStringLiteral("autorun: %1 failed: %2").arg(enable ? QStringLiteral("enabling") : QStringLiteral("disabling"), problem));
    if (error != nullptr) *error = problem;
    return false;
}

void AutoRun_FixTaskIfNeeded() {
    const auto problem = repairAutoRun(autoRunTasks(), autoRunAsAdministrator());
    if (!problem.isEmpty()) LOG_WARN(QStringLiteral("autorun: ") + problem);
}

void AutoRun_SetLeastPrivilege(const QString &exePath) { repairAutoRun(AutoRunTasks(exePath), false); }

void AutoRun_MigrateIfNeeded() {
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
    const QString program = QCoreApplication::applicationFilePath();
    const QString entry = QFileInfo(program).baseName();
    const QString ours = QStringLiteral("\"%1\" -tray").arg(QDir::toNativeSeparators(program));
    if (run.value(entry).toString() == ours && AutoRun_SetEnabled(true)) run.remove(entry);
}
