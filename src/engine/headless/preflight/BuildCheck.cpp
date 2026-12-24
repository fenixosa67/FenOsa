// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Checks.h"

#include "FenOsaVersion.h"

#include <QSysInfo>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include "include/session/Core.h"
#include "include/sys/ServiceManager.hpp"
#endif

namespace Headless::Preflight {
    // Never wrong; it is there for reports of bugs.
    void checkBuild(Survey &survey) {
        QStringList facts;
        facts << QStringLiteral("FenOsa " FENOSA_VERSION) << QStringLiteral("Qt ") + QLatin1String(qVersion());
        facts << QSysInfo::prettyProductName() + QLatin1Char(' ') + QSysInfo::currentCpuArchitecture();
#ifdef Q_OS_UNIX
        facts << QStringLiteral("kernel ") + QSysInfo::kernelVersion();
        facts << QStringLiteral("euid %1").arg(::geteuid()) << QStringLiteral("ruid %1").arg(::getuid());
#endif
#ifdef Q_OS_WIN
        facts << (Core::IsPrivileged().value_or(false) ? QStringLiteral("elevated") : QStringLiteral("not elevated"));
        if (Sys::ServiceManager::RunningAsLocalSystem()) facts << QStringLiteral("LocalSystem");
#endif
        survey.report.add({Verdict::Info, QStringLiteral("build: ") + facts.join(QStringLiteral(", ")), {}});
    }
} // namespace Headless::Preflight
