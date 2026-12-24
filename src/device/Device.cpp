// FenOsa · 2026-12-23 · GPL-3.0
#include "include/device/Device.h"

#include "include/base/Log.h"

#include <QDir>
#include <QFile>
#include <QOperatingSystemVersion>
#include <QSaveFile>
#include <QSettings>
#include <QStringList>
#include <QSysInfo>
#include <QUuid>

#include <algorithm>
#include <mutex>

using namespace Qt::StringLiterals;

namespace Device {
    namespace {
        std::mutex folderLock;
        QString idFolder;

        [[maybe_unused]] QString folder() {
            const std::lock_guard hold(folderLock);
            return idFolder;
        }

        // The maker's name of the computer and of its main board.
        [[maybe_unused]] QString windowsModel() {
            const QSettings bios(u"HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\BIOS"_s, QSettings::NativeFormat);
            QStringList names{bios.value("SystemProductName").toString().trimmed(), bios.value("BaseBoardProduct").toString().trimmed()};
            names.removeAll(QString());
            names.removeDuplicates();
            return names.isEmpty() ? QSysInfo::prettyProductName() : names.join(u'/');
        }

        DeviceDetails findOut() {
#if defined(Q_OS_WIN)
            const auto version = QOperatingSystemVersion::current();
            const auto id = QString::fromLatin1(QSysInfo::machineUniqueId());
            return {!id.isEmpty() ? id : QSysInfo::machineHostName() + u'-' + QSysInfo::productType(), u"Windows"_s,
                    u"%1.%2.%3"_s.arg(version.majorVersion()).arg(version.minorVersion()).arg(version.microVersion()), windowsModel()};
#elif defined(Q_OS_MACOS)
            return {QString::fromLatin1(QSysInfo::machineUniqueId()), u"macOS"_s, QSysInfo::productVersion(), QSysInfo::prettyProductName()};
#else
            QString id;
#ifdef Q_OS_LINUX
            for (const auto &path : {u"/etc/machine-id"_s, u"/var/lib/dbus/machine-id"_s}) {
                if (id.isEmpty()) id = IdFromFile(path);
            }
            const auto system = u"Linux"_s, version = QSysInfo::kernelVersion();
#else
            id = QString::fromLatin1(QSysInfo::machineUniqueId());
            const auto system = QSysInfo::productType(), version = QSysInfo::productVersion();
#endif
            if (id.isEmpty()) id = MadeUpId(folder());
            return {id, system, version, QSysInfo::prettyProductName()};
#endif
        }
    }

    const DeviceDetails &Details() {
        static const auto details = findOut();
        return details;
    }

    void SetIdFolder(const QString &folder) {
        const std::lock_guard hold(folderLock);
        idFolder = folder;
    }

    QString IdFromFile(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        const auto id = QString::fromLatin1(file.read(256)).trimmed();
        const auto isHex = [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F'); };
        return id.size() == 32 && std::ranges::all_of(id, isHex) ? id : QString();
    }

    QString MadeUpId(const QString &folder) {
        if (folder.isEmpty()) return {};
        const auto path = QDir(folder).absoluteFilePath(u"hwid"_s);
        if (const auto id = IdFromFile(path); !id.isEmpty()) return id;

        const auto id = QUuid::createUuid().toString(QUuid::Id128);
        QSaveFile file(path);
        const bool saved = file.open(QIODevice::WriteOnly) && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                           file.write(id.toLatin1() + '\n') > 0 && file.commit();
        if (saved) {
            LOG_INFO(u"The system has no usable machine ID, so a device ID was made up and saved to %1"_s.arg(path));
            return id;
        }
        // One that is new on every start would use up the devices that the provider allows.
        LOG_WARN(u"The system has no usable machine ID, and %1 cannot be written (%2). Subscriptions are downloaded without a device ID"_s
                     .arg(path, file.errorString()));
        return {};
    }
}
