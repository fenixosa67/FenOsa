// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/AssetUpdates.h"

#include "include/base/Base.h"
#include "include/base/BundledLists.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/ThreadCheck.h"
#include "include/net/Http.h"

#include <QDateTime>
#include <QFileInfo>

#include <algorithm>
#include <atomic>

namespace Engine::AssetUpdates {
    namespace {
        constexpr GeoFile allGeoFiles[] = {GeoFile::GeoIp, GeoFile::GeoSite};

        // The files on their way, one bit for each. Changed only on the main thread.
        std::atomic<unsigned> geoFilesLoading{0};

        unsigned geoFileBit(GeoFile file) {
            return 1u << static_cast<unsigned>(file);
        }

        QFileInfo geoFileInfo(GeoFile file, const QString &folder = GeoFolder()) {
            return QFileInfo(folder + "/" + GeoFileName(file));
        }

        QString geoFileUrl(GeoFile file) {
            const auto &settings = *Configs::dataManager->settingsRepo;
            return file == GeoFile::GeoIp ? settings.xray_geoip_url : settings.xray_geosite_url;
        }

        void downloadGeoFile(GeoFileResult &result) {
            result.error = Http::Download(result.url, result.fileName);
            if (result.error.isEmpty()) LogForUser(QStringLiteral("[Geo assets] Downloaded %1.").arg(result.fileName));
            else LogForUser(QStringLiteral("[Geo assets] %1 download failed: %2").arg(result.fileName, result.error));
        }
    }

    QString GeoFileName(GeoFile file) {
        return file == GeoFile::GeoIp ? QStringLiteral("geoip.dat") : QStringLiteral("geosite.dat");
    }

    QString GeoFolder() {
        const auto isIn = [](const QString &folder) {
            return [folder](GeoFile file) { return geoFileInfo(file, folder).isFile(); };
        };
        if (std::ranges::any_of(allGeoFiles, isIn(dataFolder))) return dataFolder;
        const auto bundled = BundledListsFolder();
        return std::ranges::all_of(allGeoFiles, isIn(bundled)) ? bundled : dataFolder;
    }

    bool HaveGeoFile(GeoFile file) {
        return geoFileInfo(file).isFile();
    }

    QList<GeoFileStatus> GeoStatus() {
        ENGINE_CHECK_MAIN_THREAD();
        QList<GeoFileStatus> statuses;
        for (const auto file : allGeoFiles) {
            const auto info = geoFileInfo(file);
            GeoFileStatus status{file, GeoFileName(file), geoFileUrl(file), info.isFile()};
            if (status.present) {
                status.size = info.size();
                status.modifiedAt = info.lastModified().toSecsSinceEpoch();
            }
            statuses << status;
        }
        return statuses;
    }

    bool UpdateGeoAssets(const GeoRequest &request, const std::function<void(const QList<GeoFileResult> &)> &done) {
        ENGINE_CHECK_MAIN_THREAD();
        unsigned wanted = 0;
        QList<GeoFileResult> results;
        for (const auto file : request.files) {
            if (wanted & geoFileBit(file)) continue;
            wanted |= geoFileBit(file);
            const auto &url = file == GeoFile::GeoIp ? request.geoipUrl : request.geositeUrl;
            results << GeoFileResult{file, GeoFileName(file), url.isEmpty() ? geoFileUrl(file) : url};
        }
        // Two downloads of one file would write the same temporary file.
        if (geoFilesLoading & wanted) return false;
        geoFilesLoading |= wanted;

        runOnNewThread([results, wanted, done, onlyMissing = request.onlyMissing]() mutable {
            for (auto &result : results) {
                result.skipped = onlyMissing && HaveGeoFile(result.file);
                if (!result.skipped) downloadGeoFile(result);
            }
            runOnUiThread([results, wanted, done] {
                geoFilesLoading &= ~wanted;
                if (done) done(results);
            });
        });
        return true;
    }

    bool GeoUpdateRunning() {
        return geoFilesLoading != 0;
    }
}
