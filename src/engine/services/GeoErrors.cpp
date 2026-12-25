// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/AssetUpdates.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/ThreadCheck.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <optional>
#include <utility>

namespace Engine::AssetUpdates {
    namespace {
        // Several cores can fail at the same moment; this is said once, and after their own messages.
        constexpr int categoryNoticeDelayMs = 300;

        // Main thread only, both.
        bool categoryNoticeDue = false;
        std::optional<QList<std::function<void()>>> geoFetchWaiters; // set while the files are on their way

        // `done` gets the errors, empty when all is well. False when others are downloading.
        bool fetchMissingGeoFiles(const std::function<void(const QString &errors)> &done) {
            GeoRequest request{.files = {}, .onlyMissing = true};
            for (const auto &status : GeoStatus()) {
                if (!status.present) request.files << status.file;
            }
            return UpdateGeoAssets(request, [done](const QList<GeoFileResult> &results) {
                QString errors;
                for (const auto &result : results) {
                    if (!result.error.isEmpty()) errors += result.fileName + ": " + result.error + "\n";
                }
                done(errors);
            });
        }

        QString missingCategoryOf(const GeoError &geo) {
            return geo.needed.isEmpty() ? EngineText::tr("a required category") : geo.needed;
        }

        // For all that need the files at this moment there is one download.
        void fetchGeoFiles(const PolicyRef &policy, const std::function<void()> &onInstalled) {
            ENGINE_CHECK_MAIN_THREAD();
            if (!geoFetchWaiters) {
                const bool started = fetchMissingGeoFiles([policy](const QString &errors) {
                    const auto waiters = std::exchange(geoFetchWaiters, std::nullopt).value();
                    policy->geoAssetDownloadFinished(errors);
                    if (!errors.isEmpty()) return;
                    for (const auto &waiter : waiters) waiter();
                });
                if (!started) {
                    LogForUser(QStringLiteral("[Geo assets] The missing files are already being downloaded by another request; "
                                               "nothing is retried."));
                    return;
                }
                geoFetchWaiters.emplace();
            }
            if (onInstalled) *geoFetchWaiters << onInstalled;
        }

        void tellMissingCategorySoon(const PolicyRef &policy, const GeoError &geo, const QString &name) {
            ENGINE_CHECK_MAIN_THREAD();
            if (std::exchange(categoryNoticeDue, true)) return;
            setTimeout([policy, geo, name] {
                categoryNoticeDue = false;
                policy->geoAssetMissingCategory(name, missingCategoryOf(geo), geo.whichFile);
            }, QCoreApplication::instance(), categoryNoticeDelayMs);
        }
    }

    GeoError ClassifyGeoError(const QString &coreError) {
        GeoError geo;
        geo.refGeoip = coreError.contains(GeoFileName(GeoFile::GeoIp));
        geo.refGeosite = coreError.contains(GeoFileName(GeoFile::GeoSite));
        geo.isGeo = geo.refGeoip || geo.refGeosite;

        // The core complains about a file that is there: so something is missing in it.
        const bool inGeosite = geo.refGeosite && HaveGeoFile(GeoFile::GeoSite);
        const bool inGeoip = geo.refGeoip && HaveGeoFile(GeoFile::GeoIp);
        if (!inGeosite && !inGeoip) return geo;
        geo.missingCategory = true;
        geo.whichFile = GeoFileName(inGeosite ? GeoFile::GeoSite : GeoFile::GeoIp);
        static const QRegularExpression category("code\\s+(\\S+)\\s+from");
        if (const auto match = category.match(coreError); match.hasMatch()) {
            geo.needed = (inGeosite ? "geosite:" : "geoip:") + match.captured(1);
        }
        return geo;
    }

    bool HandleXrayGeoError(const PolicyRef &policy, const QString &coreError, const QString &contextName, bool interactive,
                            std::function<void()> onInstalled) {
        const auto geo = ClassifyGeoError(coreError);
        if (!geo.isGeo) return false;
        if (geo.missingCategory) {
            if (interactive) runOnUiThread([=] { tellMissingCategorySoon(policy, geo, contextName); });
            else LogForUser(EngineText::tr("The Xray config \"%1\" needs \"%2\", but the installed %3 does not contain it.")
                                 .arg(contextName, missingCategoryOf(geo), geo.whichFile));
            return true;
        }
        QStringList files;
        if (geo.refGeoip) files << GeoFileName(GeoFile::GeoIp);
        if (geo.refGeosite) files << GeoFileName(GeoFile::GeoSite);
        LogForUser(EngineText::tr("The Xray config \"%1\" needs geo assets that are not installed: %2. Downloading them.")
                        .arg(contextName, files.join(", ")));
        // Queued even on the main thread, so that the caller reports its failure before a new start.
        if (auto *app = QCoreApplication::instance()) {
            runOnThread([policy, onInstalled] { fetchGeoFiles(policy, onInstalled); }, app);
        }
        return true;
    }
}
