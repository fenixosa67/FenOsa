// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/FrontEnd.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// Files that the cores need beside a config: the rule-sets of sing-box, and geoip.dat and geosite.dat of Xray.
namespace Engine::AssetUpdates {
    // ---- Rule-sets (RuleSetUpdates.cpp) ----

    struct RuleSetResult {
        bool coreReachable = false;
        bool notRunning = false; // without a profile no rule-set is loaded
        int updated = 0;
        QStringList failures; // "tag: error"
        QString error; // why there is no result at all
    };

    // Has the core download all of them again. Main thread, `done` too; false when that is already going on.
    bool UpdateRuleSets(const std::function<void(const RuleSetResult &)> &done);

    // ---- Geo files (GeoAssets.cpp) ----

    enum class GeoFile { GeoIp, GeoSite };

    QString GeoFileName(GeoFile file);
    // Where a core that starts now finds them: beside the program, which brings both along. As soon as the user's folder has
    // one, that folder counts: what is there was downloaded on purpose or is a list of the user's own. Any thread.
    QString GeoFolder();
    bool HaveGeoFile(GeoFile file);

    struct GeoFileStatus {
        GeoFile file = GeoFile::GeoIp;
        QString fileName;
        QString url; // from the settings
        bool present = false;
        qint64 size = 0;
        qint64 modifiedAt = 0; // seconds since 1970; 0: not there
    };

    QList<GeoFileStatus> GeoStatus(); // main thread

    struct GeoRequest {
        QList<GeoFile> files{GeoFile::GeoIp, GeoFile::GeoSite};
        bool onlyMissing = false;
        QString geoipUrl; // both: empty for the one from the settings
        QString geositeUrl;
    };

    struct GeoFileResult {
        GeoFile file = GeoFile::GeoIp;
        QString fileName;
        QString url;
        QString error;
        bool skipped = false; // it was there, and only missing ones were asked for
    };

    // Downloads them one after the other. Main thread, `done` too; false when one of them is already on its way.
    bool UpdateGeoAssets(const GeoRequest &request, const std::function<void(const QList<GeoFileResult> &)> &done);
    bool GeoUpdateRunning(); // any thread

    // ---- Configs that need a geo file which is not there (GeoErrors.cpp) ----

    struct GeoError {
        bool isGeo = false;
        bool refGeoip = false;
        bool refGeosite = false;
        bool missingCategory = false; // the file is there but does not have it, so another download would not help
        QString needed; // such as "geosite:example"; may be empty
        QString whichFile;
    };

    GeoError ClassifyGeoError(const QString &coreError); // any thread

    // Any thread. Whether the error of a core is about these files; then it has been dealt with here:
    // A missing file is downloaded without a question. When all have arrived, `onInstalled` runs on the main thread; never
    // before this has returned.
    // A list that the file does not have goes to the log, or to the policy when somebody is waiting for the server.
    bool HandleXrayGeoError(const PolicyRef &policy, const QString &coreError, const QString &contextName, bool interactive,
                            std::function<void()> onInstalled = {});
}
