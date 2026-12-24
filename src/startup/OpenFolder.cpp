// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/OpenFolder.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QThread>

#include <filesystem>

#include "include/base/App.h"
#include "include/base/Log.h"
#include "include/configs/outbounds/tailscale.h"
#include "include/database/DatabaseManager.h"
#include "include/database/MarkersRepo.h"
#include "include/device/Device.h"
#include "include/engine/headless/InstanceClient.h"
#include "include/startup/DataFolder.h"
#include "include/startup/FolderClaim.h"
#include "include/startup/InstanceChannel.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"
#include "include/sys/ServiceManager.hpp"
#include "include/sys/SystemProxy.hpp"

#ifdef Q_OS_WIN
#include "include/sys/windows/Hardening.h"
#include "include/sys/windows/MiniDump.h"
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Fenosa {
    namespace {
        // A link is removed, never followed.
        void removeFolder(const QString &name) {
#ifdef Q_OS_WIN
            QDir(name).removeRecursively();
#else
            // Unlike QDir's, safe even when the owner of the folder swaps a part of it for a link meanwhile.
            std::error_code ignored;
            std::filesystem::remove_all(name.toStdString(), ignored);
#endif
        }

        // Xray's lists used to be downloaded into the user's folder even when another was named.
        void fetchGeoListsFromUserFolder(const DataFolder &folder) {
            const QDir user(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
            if (!folder.own || user == folder.root) return;
            for (const auto &name : {QStringLiteral("geoip.dat"), QStringLiteral("geosite.dat")}) {
                const auto from = user.absoluteFilePath(name), to = folder.root.absoluteFilePath(name);
                if (!QFile::exists(from) || QFile::exists(to)) continue;
                if (QFile::copy(from, to)) LOG_INFO(QStringLiteral("copied %1 from %2").arg(name, user.path()));
                else LOG_WARN(QStringLiteral("could not copy %1 from %2").arg(name, user.path()));
            }
        }

        // Earlier versions could run Tor and Psiphon.
        void removeTorAndPsiphon() {
            auto &markers = *Configs::dataManager->markersRepo;
            if (markers.IsMarked(Configs::Markers::TorPsiphonLeftovers)) return;
            removeFolder(QStringLiteral("tor"));
            removeFolder(QStringLiteral("psiphon"));
            QFile::remove(QStringLiteral("tor_bridges.json"));
            QFile::remove(QStringLiteral("tor_bridges.meta.json"));
            markers.Mark(Configs::Markers::TorPsiphonLeftovers);
        }
    } // namespace

    Neighbours Neighbours::of(const DataFolder &folder) {
        Neighbours neighbours;
        neighbours.handOver = [name = folder.channelName()](const QStringList &request) {
            return InstanceChannel::send(name, request, [&name](qintptr descriptor) {
                // Another user of this computer could be listening under our name.
                QString reason;
                if (Sys::ServiceManager::PipeServerTrusted(descriptor, &reason)) return true;
                LOG_WARN(QStringLiteral("nothing was sent to %1: %2").arg(name, reason));
                return false;
            });
        };
        neighbours.headlessPid = [root = folder.root] {
            return Headless::InstanceClient::processOf(root, QStringLiteral("gui"), 500).value_or(0);
        };
        return neighbours;
    }

    Neighbours Neighbours::ofHeadless(const DataFolder &folder) {
        auto neighbours = of(folder);
        // The name can be worked out, and on Unix anybody may put a socket into the folder for temporary files.
        neighbours.trustOldSocket = [name = folder.channelName()] {
#ifdef Q_OS_WIN
            return false;
#else
            const auto path = QDir::temp().filePath(name);
            struct stat about{};
            if (::lstat(QFile::encodeName(path).constData(), &about) != 0) return false;
            if (S_ISSOCK(about.st_mode) && about.st_uid == ::geteuid()) return true;
            LOG_WARN(QStringLiteral("%1 is not a socket of this user, so it is not taken for an older FenOsa").arg(path));
            return false;
#endif
        };
        return neighbours;
    }

    void startLog(const DataFolder &folder) {
        Logging::Init(folder.config);
#ifdef Q_OS_WIN
        Windows_SetCrashDumpPath();
        Windows_ConfigureWER();
#endif
    }

    void openFolder(const DataFolder &folder, const QStringList &arguments) {
        Device::SetIdFolder(folder.config);
        QDir::setCurrent(folder.config);
#ifdef Q_OS_WIN
        // Subscriptions, server keys and logs live here.
        if (const auto problem = Sys::Hardening::closeToOtherUsers(folder.config); !problem.isEmpty()) {
            LOG_WARN(QStringLiteral("could not close the data folder to other accounts: %1").arg(problem));
        }
        // Before anything goes online: a proxy left over from a crash leads nowhere.
        SystemProxy_RecoverAfterCrash();
#endif
        removeFolder(QStringLiteral("temp"));
        fetchGeoListsFromUserFolder(folder);
        appStartEpoch = QDateTime::currentSecsSinceEpoch();

        Configs::OpenDatabase(QDir::current().absoluteFilePath(QStringLiteral("fenosa.db")).toStdString());
        removeTorAndPsiphon();
        Configs::TidyTailscaleState();

        auto &settings = *Configs::dataManager->settingsRepo;
        Logging::SetLevel(Logging::LevelFromString(settings.log_file_level));
        Stats::trafficStatsManager->Init();

        settings.argv = arguments;
        settings.flag_tray = arguments.contains(QStringLiteral("-tray"));
        settings.flag_restart_tun_on = arguments.contains(QStringLiteral("-flag_restart_tun_on"));
#ifdef FENOSA_DEBUG
        settings.flag_debug = true;
#else
        settings.flag_debug = arguments.contains(QStringLiteral("-debug"));
#endif
    }

    void startCoreThread() {
        DS_cores = new QThread;
        DS_cores->setObjectName(QStringLiteral("core"));
        DS_cores->start();
    }

    void useBundledPlugins() {
#ifdef Q_OS_LINUX
        QCoreApplication::addLibraryPath(QCoreApplication::applicationDirPath() + QStringLiteral("/usr/plugins"));
#endif
    }

    bool leaving() {
        return Configs::dataManager != nullptr && Configs::dataManager->settingsRepo->prepare_exit;
    }
} // namespace Fenosa
