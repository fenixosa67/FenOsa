// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestResults.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineText.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/engine/tests/TestSession.h"

#include <iterator>
#include <utility>

namespace Engine::Measuring {
    namespace {
        void postSome(const ObserverRef &view, const ResultUpdates &updates, Configs::ProfileColumns columns, const ResultHook &onResult) {
            if (updates.isEmpty()) return;
            runOnUiThread([view, updates, columns, onResult] {
                QList<std::shared_ptr<Configs::Profile>> profiles;
                QList<int> ids;
                for (const auto &update : updates) {
                    update.set(*update.profile);
                    profiles << update.profile;
                    ids << update.profile->id;
                }
                Configs::dataManager->profilesRepo->SaveColumns(profiles, columns);
                view->testedProfilesChanged(ids);
                if (!onResult) return;
                for (const auto &profile : std::as_const(profiles)) onResult(profile);
            });
        }

        QString nameForLog(int id) {
            const auto profile = id >= 0 ? Configs::dataManager->profilesRepo->GetProfile(id) : nullptr;
            return profile != nullptr ? profile->outbound->titleWithType() : EngineText::tr("a tested profile");
        }
    }

    bool IsAborted(const QString &error) {
        return error.contains("test aborted") || error.contains("context canceled");
    }

    void PostResults(const ObserverRef &view, ResultUpdates updates, Configs::ProfileColumns columns, const ResultHook &onResult) {
        ResultUpdates inconclusive;
        const auto isInconclusive = [](const ResultUpdate &update) { return !update.conclusive; };
        std::copy_if(updates.cbegin(), updates.cend(), std::back_inserter(inconclusive), isInconclusive);
        updates.removeIf(isInconclusive);
        postSome(view, inconclusive, columns, {});
        postSome(view, updates, columns, onResult);
    }

    bool TakenAnswers::take(const std::string &outbound) {
        const QMutexLocker locker(&mutex);
        const auto before = outbounds.size();
        outbounds.insert(QByteArray::fromStdString(outbound));
        return outbounds.size() > before;
    }

    bool BoxErrors::report(const QString &text, const Configs::Profile &profile, const QString &error) {
        const auto name = profile.outbound->titleWithType();
        const auto geo = AssetUpdates::ClassifyGeoError(error);
        if (!geo.isGeo) {
            LogForUser(text.arg(name, error));
            return false;
        }
        const auto problem = geo.missingCategory ? geo.whichFile + ':' + geo.needed : QString();
        {
            const QMutexLocker locker(&mutex);
            if (geoFiles.contains(problem)) return !geo.missingCategory;
            geoFiles.insert(problem);
        }
        AssetUpdates::HandleXrayGeoError(session.policy(), error, name, session.interactive());
        return !geo.missingCategory;
    }

    std::shared_ptr<Configs::Profile> ProfileOfAnswer(int id) {
        if (id == -1) {
            LogForUser(EngineText::tr("Something is very wrong, the subject ent cannot be found!"));
            return nullptr;
        }
        auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr) LogForUser(EngineText::tr("Profile manager data is corrupted, try again."));
        return profile;
    }

    void ReportFailedBox(const TestSession &session, const QString &text, const QString &coreError, int profile) {
        if (IsAborted(coreError)) return;
        if (AssetUpdates::HandleXrayGeoError(session.policy(), coreError, nameForLog(profile), session.interactive())) return;
        LogForUser(text.arg(coreError.isEmpty() ? EngineText::tr("The core did not answer the test") : coreError));
    }
}
