// FenOsa · 2026-12-23 · GPL-3.0
#include "include/session/Core.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include "include/sys/windows/guihelper.h"
#else
#include <QFile>
#include <sys/stat.h>
#endif

using namespace Qt::StringLiterals;

namespace Core {
    namespace {
        std::optional<API::PrivilegeInfo> known;

        bool ask(int timeoutMs) {
            if (API::defaultClient == nullptr || !API::defaultClient->IsConnected()) return false;
            bool answered = false;
            const auto rights = API::defaultClient->Privileges(&answered, timeoutMs); // 0: as long as it takes by default
            if (answered) known = rights;
            return answered;
        }
    }

    QString ProgramPath() {
#ifdef FENOSA_CORE_IN_PATH
        // Some distributions start the core through a program of their own that gives it its rights.
        if (const auto wrapper = QStandardPaths::findExecutable(u"FenoCore"_s); !wrapper.isEmpty()) return wrapper;
#endif
#ifdef Q_OS_WIN
        const auto name = u"FenoCore.exe"_s;
#else
        const auto name = u"FenoCore"_s;
#endif
        return QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + u'/' + name);
    }

#ifdef Q_OS_UNIX
    bool HasRightsOfItsOwn() {
        struct stat core{};
        return ::stat(QFile::encodeName(ProgramPath()).constData(), &core) == 0 && core.st_uid == 0 && (core.st_mode & S_ISUID) != 0;
    }
#endif

    std::optional<API::PrivilegeInfo> Rights() { return known; }

    void SetRights(const API::PrivilegeInfo &rights) { known = rights; }

    std::optional<bool> IsPrivileged() {
#ifdef Q_OS_WIN
        if (Windows_IsInAdmin()) return true;
#endif
        return known ? std::optional(known->privileged) : std::nullopt;
    }

    bool AskIsPrivileged() {
        if (!IsPrivileged()) ask(0);
        return IsPrivileged().value_or(false);
    }

    void RecheckTunDevice([[maybe_unused]] int timeoutMs) {
#ifndef Q_OS_WIN
        if (known && known->tunDevice == false) ask(timeoutMs);
#endif
    }
}
