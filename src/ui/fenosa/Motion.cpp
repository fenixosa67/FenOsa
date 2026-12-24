// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Motion.h"

#include "include/database/DatabaseManager.h"

#include <QtGlobal>

#if defined(Q_OS_MACOS)
#include "include/sys/macos/MacOS.h"
#elif defined(Q_OS_UNIX)
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QSettings>
#include <QStandardPaths>
#include <optional>
#elif defined(Q_OS_WIN)
#include "include/sys/windows/guihelper.h"
#endif

namespace Fenosa::Motion {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    namespace {
        struct Desktop {
            std::optional<bool> plasma; // read from its file
            bool gnome = false;         // comes later, from another process
        };

        Desktop &desktop() {
            static Desktop known;
            return known;
        }

        // The slider for the speed of animations; its end is called "Instant" and stored as 0.
        bool plasmaWantsLess() {
            const auto folder = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
            const QSettings file(folder + QStringLiteral("/kdeglobals"), QSettings::IniFormat);
            bool isNumber = false;
            const double speed = file.value(QStringLiteral("KDE/AnimationDurationFactor")).toDouble(&isNumber);
            return isNumber && speed <= 0;
        }

        // Portals before 2023 know only Read, which wraps the value twice.
        void askPortal(bool isOldOne) {
            auto call = QDBusMessage::createMethodCall(
                QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
                QStringLiteral("org.freedesktop.portal.Settings"), isOldOne ? QStringLiteral("Read") : QStringLiteral("ReadOne"));
            call.setArguments({QStringLiteral("org.gnome.desktop.interface"), QStringLiteral("enable-animations")});
            auto *waiting = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 5000), qApp);
            QObject::connect(waiting, &QDBusPendingCallWatcher::finished, qApp, [isOldOne](QDBusPendingCallWatcher *ended) {
                ended->deleteLater();
                const auto reply = ended->reply();
                if (reply.type() == QDBusMessage::ErrorMessage) {
                    if (!isOldOne && reply.errorName() != QLatin1String("org.freedesktop.DBus.Error.NoReply")) askPortal(true);
                    return;
                }
                auto value = reply.arguments().value(0);
                while (value.canConvert<QDBusVariant>()) value = value.value<QDBusVariant>().variant();
                if (value.typeId() == QMetaType::Bool) desktop().gnome = !value.toBool();
            });
        }
    }
#endif

    bool systemWantsLess() {
#if defined(Q_OS_WIN)
        return !Windows_ClientAreaAnimation();
#elif defined(Q_OS_MACOS)
        return Mac_ReduceMotion();
#elif defined(Q_OS_UNIX)
        auto &known = desktop();
        if (!known.plasma) {
            known.plasma = plasmaWantsLess();
            // Not waited for: the portal may have to be started first.
            if (QDBusConnection::sessionBus().isConnected()) askPortal(false);
        }
        return *known.plasma || known.gnome;
#else
        return false;
#endif
    }

    bool allowed() { return Configs::dataManager->settingsRepo->ui_animations && !systemWantsLess(); }
} // namespace Fenosa::Motion
