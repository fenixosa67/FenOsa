// FenOsa · 2026-12-23 · GPL-3.0
#include "include/device/Device.h"
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Paths.h"

#include <QDir>
#include <QSysInfo>

namespace Headless::Preflight {
    namespace {
        // Where Device::Details() will find the ID of this device. Asking it would create one.
#if defined(Q_OS_WIN)
        Finding findDeviceId(const QString &) {
            const bool hasGuid = !QSysInfo::machineUniqueId().isEmpty();
            return {Verdict::Info, hasGuid ? QStringLiteral("hwid: the Windows MachineGuid") : QStringLiteral("hwid: the host name (no Windows MachineGuid)"), {}};
        }
#elif defined(Q_OS_MACOS)
        Finding findDeviceId(const QString &) {
            const bool hasUuid = !QSysInfo::machineUniqueId().isEmpty();
            return {Verdict::Info,
                    hasUuid ? QStringLiteral("hwid: the IOPlatformUUID")
                            : QStringLiteral("hwid: none (no IOPlatformUUID); subscriptions are fetched without a device ID"),
                    {}};
        }
#else
        // Empty: the system has none.
        QString idOfSystem() {
#ifdef Q_OS_LINUX
            for (const auto &path : {QStringLiteral("/etc/machine-id"), QStringLiteral("/var/lib/dbus/machine-id")}) {
                if (!Device::IdFromFile(path).isEmpty()) return path;
            }
            return {};
#else
            return QSysInfo::machineUniqueId().isEmpty() ? QString() : QStringLiteral("the system host ID");
#endif
        }

        Finding findDeviceId(const QString &configFolder) {
            if (const auto system = idOfSystem(); !system.isEmpty()) return {Verdict::Info, QStringLiteral("hwid: ") + system, {}};
            const auto own = QDir(configFolder).absoluteFilePath(QStringLiteral("hwid"));
            if (!Device::IdFromFile(own).isEmpty()) {
                return {Verdict::Info, QStringLiteral("hwid: %1 (no usable machine-id)").arg(shown(own)), {}};
            }
            if (mayCreateIn(configFolder)) {
                return {Verdict::Info, QStringLiteral("hwid: no usable machine-id; the first start generates one into ") + shown(own), {}};
            }
            return {Verdict::Warning,
                    QStringLiteral("hwid: no usable machine-id, and %1 cannot be written, so subscriptions are fetched without a device ID").arg(shown(own)),
                    {QStringLiteral("sudo systemd-machine-id-setup, or make the data dir writable")}};
        }
#endif
    } // namespace

    // Providers count the devices by it.
    void checkDeviceId(Survey &survey) {
        survey.report.add(findDeviceId(survey.subject.folder.config));
    }
} // namespace Headless::Preflight
