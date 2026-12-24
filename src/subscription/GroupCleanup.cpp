// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/GroupCleanup.h"

#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/database/Database.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/Lifecycle.h"
#include "include/subscription/ServerIntake.h"

#include <QThreadPool>

#include <atomic>
#include <vector>

namespace Subscription {
    namespace {
        QStringList namesOf(const QList<ServerPtr> &servers) {
            QStringList names;
            for (const auto &server : servers) names << server->outbound->titleWithType();
            return names;
        }

        QList<int> idsOf(const QList<ServerPtr> &servers) {
            QList<int> ids;
            for (const auto &server : servers) ids << server->id;
            return ids;
        }

        // Which servers the core cannot use, in their order. Nothing when it does not answer: every check fails then.
        std::optional<std::vector<char>> refusedByCore(const QList<ServerPtr> &servers) {
            std::vector<char> refused(static_cast<std::size_t>(servers.size()));
            std::atomic<bool> silent = false;
            QThreadPool pool;
            pool.setMaxThreadCount(10); // these mostly wait for the core
            for (std::size_t i = 0; i < refused.size(); ++i) {
                pool.start([&, i] {
                    if (silent) return;
                    bool unreachable = false;
                    refused[i] = !Configs::IsValid(servers[static_cast<qsizetype>(i)], &unreachable);
                    if (unreachable) silent = true;
                });
            }
            pool.waitForDone();
            if (silent) return {};
            return refused;
        }
    }

    QString Listed(const QStringList &names, const QString &mark, const QString &word) {
        constexpr qsizetype tooMany = 1000;
        if (names.size() >= tooMany) return QStringLiteral("%1 %2 %3\n").arg(mark, word).arg(names.size());
        QString lines;
        for (const auto &name : names) lines += mark + QLatin1Char(' ') + name + QLatin1Char('\n');
        return lines;
    }

    void EachServer(const QList<int> &ids, const std::function<void(const ServerPtr &)> &visit) {
        for (qsizetype start = 0; start < ids.size(); start += Configs::IdsPerRead) {
            const auto portion = Configs::dataManager->profilesRepo->GetProfileBatch(ids.sliced(start, std::min<qsizetype>(Configs::IdsPerRead, ids.size() - start)));
            for (const auto &server : portion) {
                if (server != nullptr) visit(server);
            }
        }
    }

    QList<int> GroupCleanup::servers() const {
        const auto selectors = Configs::dataManager->profilesRepo->GetProfileIdsByType(QStringLiteral("autoselector"));
        const QSet<int> own(selectors.begin(), selectors.end());
        auto ids = group->Profiles();
        ids.removeIf([&own](int id) { return own.contains(id); });
        return ids;
    }

    GroupCleanup::Removal GroupCleanup::remove(const QList<int> &ids) {
        if (ids.isEmpty()) return {};
        const auto &profiles = Configs::dataManager->profilesRepo;
        const bool mayStop = Configs::Settings().allow_stopping_active_profile;
        const int running = Engine::Lifecycle::ResumeTargetId();
        const auto server = mayStop && ids.contains(running) ? profiles->GetProfile(running) : nullptr;

        auto deleted = ids;
        QList<Configs::HopReference> cleared;
        if (!profiles->BatchDeleteProfiles(deleted, mayStop, false, &cleared)) {
            troubled = true;
            return {};
        }
        gone << deleted;
        if (server != nullptr) stopped = server;
        for (const auto &hop : cleared) {
            leftBy << (hop.role == Configs::HopRole::Front ? QObject::tr("%1 (front proxy)") : QObject::tr("%1 (landing proxy)")).arg(hop.groupName);
        }

        const QSet<int> done(deleted.begin(), deleted.end());
        Removal removal{.deleted = deleted};
        for (const int id : ids) {
            if (!done.contains(id)) removal.spared << id;
        }
        return removal;
    }

    void GroupCleanup::removeAndTell(const QString &heading, const QList<ServerPtr> &doomed) {
        const auto removal = remove(idsOf(doomed));
        for (const int id : removal.spared) inUse << id;
        if (removal.deleted.isEmpty()) return;
        auto deleted = doomed;
        deleted.removeIf([&removal](const ServerPtr &server) { return removal.spared.contains(server->id); });
        sections += QLatin1Char('\n') + heading.arg(deleted.size()) + QLatin1Char('\n') + Listed(namesOf(deleted), QStringLiteral("[-]"), QStringLiteral("removed"));
    }

    void GroupCleanup::removeFlagged() {
        const auto options = group->sub_options;
        if (!options.remove_duplicates && !options.remove_insecure && !options.remove_invalid) return;
        QList<ServerPtr> left;
        EachServer(servers(), [&left](const ServerPtr &server) { left << server; });

        // Each server is named under the first rule that takes it.
        const auto removeWhere = [&](const QString &heading, const auto &flagged) {
            QList<ServerPtr> doomed;
            QList<ServerPtr> rest;
            for (qsizetype i = 0; i < left.size(); ++i) (flagged(i) ? doomed : rest) << left[i];
            left = rest;
            removeAndTell(heading, doomed);
        };
        if (options.remove_duplicates) {
            const auto first = idsOf(Configs::WithoutRepeats(left));
            const QSet<int> unique(first.begin(), first.end());
            removeWhere(QObject::tr("Removed %1 duplicate profiles:"), [&](qsizetype i) { return !unique.contains(left[i]->id); });
        }
        if (options.remove_insecure) {
            removeWhere(QObject::tr("Removed %1 insecure profiles:"), [&](qsizetype i) { return left[i]->outbound->effectiveSecurity().isInsecure(); });
        }
        if (options.remove_invalid) {
            if (const auto refused = refusedByCore(left)) {
                removeWhere(QObject::tr("Removed %1 invalid profiles:"), [&](qsizetype i) { return (*refused)[static_cast<std::size_t>(i)] != 0; });
            } else {
                LogForUser(QObject::tr("Skipped removing invalid profiles: the core is unreachable."));
            }
        }
    }

    QList<int> GroupCleanup::applyCountries(const CountryRules &rules, QHash<QByteArray, QString> verdicts, bool last) {
        QList<int> unknown;
        QList<ServerPtr> refused;
        bool anyAccepted = false;
        const auto countryOf = [](const ServerPtr &server) { return server->test_country.trimmed().toUpper(); };
        EachServer(servers(), [&](const ServerPtr &server) {
            const auto country = countryOf(server);
            if (country.isEmpty()) {
                unknown << server->id;
            } else if (rules.accepts(country)) {
                anyAccepted = true;
                verdicts.insert(ContentOf(*server), country);
            } else {
                refused << server;
            }
        });

        if (!refused.isEmpty() && (last || unknown.isEmpty())) {
            if (anyAccepted) {
                for (const auto &server : refused) verdicts.insert(ContentOf(*server), countryOf(server));
                removeAndTell(QObject::tr("Removed %1 profiles outside the country rules:"), refused);
            } else {
                // Rules that leave nothing are a mistake more likely than a wish.
                sections += QLatin1Char('\n') + QObject::tr("The country rules accept none of the %1 tested profiles, so none were removed.").arg(refused.size());
            }
        }
        Configs::dataManager->groupsRepo->SetCountryVerdicts(group->id, verdicts);
        return unknown;
    }

    void GroupCleanup::removeUnavailable(qint64 testedSince) {
        QList<ServerPtr> dead;
        EachServer(servers(), [&](const ServerPtr &server) {
            // A test that was stopped halfway leaves older results, which say nothing about now.
            if (server->IsUnavailable() && server->latency_at >= testedSince) dead << server;
        });
        removeAndTell(QObject::tr("Removed %1 unavailable profiles:"), dead);
    }

    void GroupCleanup::reconnect() const {
        if (stopped == nullptr) return;
        const auto label = stopped->outbound->titleWithType();
        const auto name = stopped->outbound->name;
        QList<int> heirs;
        if (!name.isEmpty()) {
            EachServer(servers(), [&](const ServerPtr &server) {
                if (server->type == stopped->type && server->outbound->name == name) heirs << server->id;
            });
        }
        if (heirs.size() == 1) {
            LogForUser(QObject::tr("%1 was replaced by the update; connecting to the profile with the same name.").arg(label));
            Engine::EngineEvents::SubscriptionReplacedRunning(heirs.first());
        } else {
            LogForUser(QObject::tr("%1 was removed by the update and stays stopped: no single profile with the same name replaces it.").arg(label));
        }
    }

    QString GroupCleanup::account() const {
        auto text = sections;
        if (!inUse.isEmpty()) text += QLatin1Char('\n') + QObject::tr("The running profile was kept.");
        if (!leftBy.isEmpty()) {
            text += QLatin1Char('\n') + QObject::tr("These groups used a deleted profile as their front or landing proxy. It was removed from them, so they connect without it:");
            for (const auto &line : leftBy) text += QLatin1Char('\n') + line;
        }
        return text;
    }
}
