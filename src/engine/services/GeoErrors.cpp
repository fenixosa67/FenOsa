// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/AssetUpdates.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/ThreadCheck.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <atomic>
#include <optional>
#include <utility>

namespace Engine::AssetUpdates {
    namespace {
        // Several cores can fail at the same moment; the question comes once, and after their own messages.
        constexpr int geoQuestionDelayMs = 300;

        std::atomic<bool> geoFetchUnattended{false};
        // Main thread only, both.
        bool geoQuestionOpen = false;
        std::optional<QList<std::function<void()>>> geoFetchWaiters; // set while an unattended fetch is on its way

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

        // ---- Without a question ----

        void fetchGeoFilesUnattended(const PolicyRef &policy, const std::function<void()> &onInstalled) {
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

        void handleGeoErrorQuietly(const PolicyRef &policy, const GeoError &geo, const QString &name, const std::function<void()> &onInstalled) {
            if (geo.missingCategory) {
                LogForUser(EngineText::tr("The Xray config \"%1\" needs \"%2\", but the installed %3 does not contain it.")
                                .arg(name, missingCategoryOf(geo), geo.whichFile));
                return;
            }
            QStringList files;
            if (geo.refGeoip) files << GeoFileName(GeoFile::GeoIp);
            if (geo.refGeosite) files << GeoFileName(GeoFile::GeoSite);
            const auto missing = files.join(", ");
            if (!geoFetchUnattended) {
                LogForUser(EngineText::tr("The Xray config \"%1\" needs geo assets that are not installed: %2. Connect to it from the window to download them.")
                                .arg(name, missing));
                return;
            }
            LogForUser(QStringLiteral("[Geo assets] The Xray config \"%1\" needs geo assets that are not installed: %2. Downloading them.")
                            .arg(name, missing));
            // Queued even on the main thread, so that the caller reports its failure before a new start.
            if (auto *app = QCoreApplication::instance()) {
                runOnThread([policy, onInstalled] { fetchGeoFilesUnattended(policy, onInstalled); }, app);
            }
        }

        // ---- With a question ----

        void fetchGeoFilesAsAnswered(const PolicyRef &policy) {
            const bool started = fetchMissingGeoFiles([policy](const QString &errors) {
                if (errors.isEmpty()) LogForUser(EngineText::tr("Downloaded Xray geo asset files."));
                policy->geoAssetDownloadFinished(errors);
            });
            // The API may have begun it while the question was open.
            if (!started) LogForUser(EngineText::tr("Geo asset files are already being downloaded."));
        }

        void askAboutGeoFiles(const PolicyRef &policy, const QString &coreError, const QString &name) {
            // Once more, as the files may have come meanwhile.
            const auto geo = ClassifyGeoError(coreError);
            if (geo.missingCategory) {
                policy->geoAssetMissingCategory(name, missingCategoryOf(geo), geo.whichFile);
                geoQuestionOpen = false;
                return;
            }
            policy->confirmGeoAssetDownload(name, [policy](bool confirmed) {
                geoQuestionOpen = false;
                if (confirmed) fetchGeoFilesAsAnswered(policy);
            });
        }

        void askAboutGeoFilesSoon(const PolicyRef &policy, const QString &coreError, const QString &name) {
            if (geoQuestionOpen || GeoUpdateRunning()) return;
            geoQuestionOpen = true;
            setTimeout([policy, coreError, name] { askAboutGeoFiles(policy, coreError, name); }, QCoreApplication::instance(), geoQuestionDelayMs);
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

    void SetUnattendedFetch(bool enabled) {
        geoFetchUnattended = enabled;
    }

    bool HandleXrayGeoError(const PolicyRef &policy, const QString &coreError, const QString &contextName, bool prompt,
                            std::function<void()> onInstalled) {
        const auto geo = ClassifyGeoError(coreError);
        if (!geo.isGeo) return false;
        if (prompt) runOnUiThread([=] { askAboutGeoFilesSoon(policy, coreError, contextName); });
        else handleGeoErrorQuietly(policy, geo, contextName, onInstalled);
        return true;
    }
}
