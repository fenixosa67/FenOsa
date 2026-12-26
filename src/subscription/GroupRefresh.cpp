// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/GroupRefresh.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "include/base/UserLog.h"
#include "include/routing/GroupRoute.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/Lifecycle.h"
#include "include/session/Running.h"
#include "include/subscription/DocumentImport.h"
#include "include/subscription/DocumentReader.h"
#include "include/subscription/GroupUpdater.h"
#include "include/subscription/ProviderRouting.h"
#include "include/subscription/ServerIntake.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QUrl>

#include <algorithm>

namespace Subscription {
    namespace {
        using Failure = UpdateOutcome::Failure;

        // Whether the text may become the name of a group by itself: short, and neither an address nor markup.
        bool isFitName(const QString &name, const QUrl &address) {
            constexpr qsizetype longest = 80;
            if (name.isEmpty() || name.size() > longest || name == address.fileName()) return false;
            if (name.contains(QLatin1String("://")) || name.contains(u'<') || name.contains(u'>')) return false;
            return address.host().isEmpty() || !name.contains(address.host(), Qt::CaseInsensitive);
        }

        void sendDeviceIdAndRetry(int gid, Surface surface) {
            const auto &groups = Configs::dataManager->groupsRepo;
            const auto group = groups->GetGroup(gid);
            if (group == nullptr || group->archive) return;
            group->sub_options.send_hwid = Configs::sendHwid::on;
            if (!groups->Save(group)) return;
            Engine::EngineEvents::GroupsChanged();
            updater()->RefreshGroup(gid, nullptr, surface);
        }

        QStringList labelsOf(const QList<SavedServer> &servers, const auto &chosen) {
            QStringList labels;
            for (const auto &server : servers) {
                if (chosen(server.id)) labels << server.label;
            }
            return labels;
        }
    }

    GroupRefresh::GroupRefresh(int gid, Surface surface, Tests tests)
        : group(Configs::dataManager->groupsRepo->GetGroup(gid)), surface(surface), tests(std::move(tests)), outcome{.gid = gid} {}

    UpdateOutcome GroupRefresh::run() {
        if (!load() || !worthTaking() || !makeRoom() || !takeServers()) return outcome;
        settle();
        announce();
        startTests();
        if (outcome.ok()) {
            nameGroup();
            if (wantsRouting) takeRouting();
        }
        return outcome;
    }

    // ---- The document ----

    bool GroupRefresh::load() {
        if (group == nullptr) {
            outcome = UpdateOutcome::groupGone(outcome.gid);
            return false;
        }
        if (group->archive) {
            outcome = UpdateOutcome::failed(group->id, Failure::NoGroup, QStringLiteral("The group is archived."));
            return false;
        }
        url = group->url.trimmed();
        identity = ResolveIdentity(group.get());
        download = Fetch(url, group->name, identity);
        if (download.device.refused()) {
            refusedByDevice();
            return false;
        }
        if (!download.ok()) {
            notLoaded();
            return false;
        }
        if (group->url.trimmed() != url) {
            LogForUser(QObject::tr("The URL of %1 changed during the update, so the result was discarded.").arg(group->name));
            outcome.failure = Failure::Fetch;
            outcome.error = QStringLiteral("The subscription URL changed during the update.");
            return false;
        }

        // Now, as the document is not kept.
        wantsRouting = group->import_sub_route;
        if (wantsRouting) download.routing = RoutingOf(download);
        const bool lacksRouting = wantsRouting && download.routing.isEmpty();
        const bool lacksPins = ServerTwins::mayComplete(download.body);
        QByteArray alternate;
        if ((lacksRouting || lacksPins) && !identity.userAgent.startsWith(QLatin1String("Happ/"), Qt::CaseInsensitive)) {
            const auto routing = AskForRouting(url, identity, &alternate, lacksPins);
            if (lacksRouting) download.routing = routing;
            if (group->url.trimmed() != url || wantsRouting != group->import_sub_route) {
                outcome.failure = Failure::Fetch;
                outcome.error = QObject::tr("The subscription settings changed during the update.");
                return false;
            }
            twins.learn(alternate);
        }
        if (lacksRouting) {
            // Only unambiguous leastPing entries can replace a single VLESS link.
            // Never bring across unrelated listeners, file logging or API configuration.
            QSet<QString> seen, repeated;
            for (const auto &entry : QJsonDocument::fromJson(alternate).array()) {
                const auto config = entry.toObject();
                const auto name = config["remarks"].toString();
                if (name.isEmpty()) continue;
                if (seen.contains(name)) repeated.insert(name);
                seen.insert(name);
                const auto balancers = config["routing"].toObject()["balancers"].toArray();
                if (!std::any_of(balancers.begin(), balancers.end(), [](const QJsonValue &b) {
                    return b.toObject()["strategy"].toObject()["type"].toString() == QLatin1String("leastPing");
                })) continue;
                QJsonObject safe;
                for (const auto key : {"remarks", "inbounds", "outbounds", "routing", "dns", "observatory", "burstObservatory"})
                    if (config.contains(key)) safe.insert(key, config[key]);
                ReadDocument(QJsonDocument(QJsonArray{safe}).toJson(QJsonDocument::Compact),
                             {.server = [&](ServerPtr p) { if (p->Custom()) balanced.insert(name, p); }});
            }
            for (const auto &name : repeated) balanced.remove(name);
        }
        nameless = group->name.isEmpty() || group->name == QUrl(url).host() || (group->sub_last_update == 0 && group->name == QStringLiteral("Подписка"));
        options = group->sub_options;
        filter.emplace(options);
        cleanup.emplace(group);
        if (lacksPins && alternate.isEmpty()) EachServer(cleanup->servers(), [this](const ServerPtr &server) { twins.learn(*server); });
        for (const auto &warning : filter->warnings()) LogForUser(QObject::tr("Filters of %1: %2").arg(group->name, warning));
        if (filter->countries().active()) verdicts = Configs::dataManager->groupsRepo->CountryVerdicts(group->id);
        return true;
    }

    // What came is a placeholder or an error page, so the group keeps its servers.
    void GroupRefresh::refusedByDevice() {
        const auto &device = download.device;
        outcome.failure = Failure::Fetch;
        outcome.deviceAnswer = device;
        outcome.sentDeviceId = identity.sendHwid;
        auto &report = outcome.report;
        const auto refuse = [&](const char *error, const QString &reason) {
            outcome.error = QLatin1String(error) + QStringLiteral("; the group was left unchanged.");
            report.addFatal(reason.arg(group->name));
        };
        if (!identity.sendHwid && device.required()) {
            refuse("The server serves only apps that send their HWID",
                   QCoreApplication::translate("Validation", "%1 serves its profiles only to apps that send this device's ID (HWID), so the group was left unchanged. Feno sends it only for the subscriptions you allow."));
            report.addAction(QCoreApplication::translate("Validation", "Send HWID for this subscription"),
                             [gid = group->id, surface = surface] { sendDeviceIdAndRetry(gid, surface); });
        } else if (device.limitReached) {
            refuse("The subscription's device limit is reached",
                   QCoreApplication::translate("Validation", "%1 refused this device because the subscription's device limit is reached, so the group was left unchanged. Remove a device in your provider's panel or bot, then update the group."));
        } else if (device.blocked) {
            refuse("The server blocked this device", QCoreApplication::translate("Validation", "%1 blocked this device, so the group was left unchanged."));
        } else {
            refuse("The server did not accept this device's HWID",
                   QCoreApplication::translate("Validation", "%1 did not accept this device's ID (HWID), so the group was left unchanged."));
        }
        if (download.info.valid) {
            if (!download.info.announce.isEmpty()) report.addFatal(QObject::tr("Announcement from %1: %2").arg(group->name, download.info.announce));
            saveNotes();
        }
        LogReport(report);
        show(report);
    }

    void GroupRefresh::notLoaded() {
        outcome.failure = Failure::Fetch;
        outcome.error = QStringLiteral("Could not download the subscription: %1").arg(download.error);
        outcome.deviceAnswer = download.device;
        outcome.sentDeviceId = identity.sendHwid;
        outcome.report.addFatal(QCoreApplication::translate("Validation", "Could not download the subscription: %1").arg(download.error));
        if (surface == Surface::Report) {
            outcome.report.addFatal(QCoreApplication::translate("Validation", "The group %1 was created, but its first download failed. Update it to try again; if the download keeps failing, check the link with the provider.").arg(group->name));
        }
        show(outcome.report);
    }

    // Reads the document without saving anything. Not a single server is far likelier a broken answer, or a filter that a renaming
    // at the provider has outdated, than a subscription without servers: the group is not touched then.
    bool GroupRefresh::worthTaking() {
        int found = 0;
        int accepted = 0;
        ImportReport remarks;
        QSet<QString> seenNames;
        ReadDocument(download.body, {.server = [&](const std::shared_ptr<Configs::Profile> &server) {
                                         ++found;
                                         twins.complete(*server);
                                         const auto name = server->outbound->name;
                                         if (seenNames.contains(name)) balanced.remove(name);
                                         seenNames.insert(name);
                                         if (passes(*server, verdicts.isEmpty() ? QByteArray() : ContentOf(*server))) ++accepted;
                                     },
                                     .report = [&remarks](const ParseReport &item) { remarks.add(item); }});
        if (accepted > 0) {
            saveNotes();
            return true;
        }

        if (found > 0) {
            ImportReport report;
            report.addFatal(QObject::tr("The filters of %1 remove all %2 profiles of the subscription, so the group was left unchanged.").arg(group->name).arg(found));
            return nothingToTake(std::move(report), QStringLiteral("The filters remove every profile of the subscription, so the group was left unchanged."));
        }

        if (IsWebPage(download.body)) {
            remarks.addFatal(QObject::tr("The server returned a web page instead of a subscription. If it is a CAPTCHA or a bot check, ask the provider for a link that works without it."));
        }
        // With the traffic or the devices used up some panels send an empty list and say why in the announcement.
        if (download.info.valid && !download.info.announce.isEmpty()) {
            remarks.addFatal(QObject::tr("Announcement from %1: %2").arg(group->name, download.info.announce));
        }
        remarks.addFatal(QObject::tr("No profiles found in the subscription: %1 was left unchanged.").arg(group->name));
        const auto error = remarks.fatalReasons().join(u'\n');
        return nothingToTake(std::move(remarks), error);
    }

    bool GroupRefresh::nothingToTake(ImportReport report, const QString &error) {
        if (download.info.valid) saveNotes();
        LogReport(report);
        OfferLinkedSubscriptions(report);
        show(report);
        outcome.failure = Failure::Empty;
        outcome.error = error;
        outcome.report = std::move(report);
        return false;
    }

    void GroupRefresh::saveNotes() const {
        group->sub_info = download.info;
        group->info.clear();
        Configs::dataManager->groupsRepo->Save(group);
    }

    void GroupRefresh::show(const ImportReport &report) const {
        if (surface == Surface::Log) return;
        ShowImportReport(QCoreApplication::translate("Validation", "New subscription: %1").arg(group->name), report);
    }

    // ---- The servers ----

    // A server that an earlier test found in some country is known to be there now too.
    bool GroupRefresh::passes(Configs::Profile &server, const QByteArray &content) const {
        const auto country = content.isEmpty() ? QString() : verdicts.value(content);
        if (filter->judge(server, country) != ImportFilter::Verdict::Keep) return false;
        if (!country.isEmpty()) server.test_country = country;
        return true;
    }

    // With "clear before an update" on, deletes the old servers first.
    bool GroupRefresh::makeRoom() {
        const bool clear = Configs::Settings().sub_clear;
        if (clear) {
            LogForUser(QObject::tr("Clearing profiles..."));
            readSaved();
            QList<int> doomed;
            for (const auto &server : saved) {
                if (!working.contains(server.id)) doomed << server.id;
            }
            cleanup->remove(doomed);
            if (cleanup->failed()) {
                outcome.failure = Failure::Database;
                outcome.error = QStringLiteral("The old profiles could not be deleted from the database.");
                return false;
            }
        }
        // Those that were spared still belong to the subscription, so they are compared like any others.
        readSaved();
        before = group->Profiles();
        cleared = clear && saved.isEmpty();
        return true;
    }

    void GroupRefresh::readSaved() {
        saved.clear();
        working.clear();
        EachServer(cleanup->servers(), [this](const ServerPtr &server) {
            saved.append({.id = server->id, .content = ContentOf(*server), .identity = IdentityOf(*server),
                          .label = server->outbound->titleWithType(), .name = server->outbound->name});
            // The filters go first: a server that they refuse is not worth keeping.
            if (options.keep_working && server->IsWorking() && filter->judge(*server, server->test_country) == ImportFilter::Verdict::Keep) {
                working << server->id;
            }
        });
    }

    bool GroupRefresh::takeServers() {
        GroupDiff diff(saved);
        ServerIntake intake(group->id, saved.isEmpty() ? nullptr : &diff);
        const bool byCountry = filter->countries().active();
        QSet<QByteArray> contents;
        int filteredOut = 0;

        LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Processing subscription data..."));
        ReadDocument(std::move(download.body), {.server = [&](ServerPtr server) {
                                                    twins.complete(*server);
                                                    if (server->XrayVLESS()) server = balanced.value(server->outbound->name, server);
                                                    const auto content = byCountry || !saved.isEmpty() ? ContentOf(*server) : QByteArray();
                                                    if (byCountry) contents << content;
                                                    if (passes(*server, content)) intake.add(server, content);
                                                    else ++filteredOut;
                                                },
                                                .report = [this](const ParseReport &item) { outcome.report.add(item); }});
        intake.store();
        LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Process complete, applying..."));

        const auto stored = intake.ids().size();
        outcome.report.setImported(static_cast<int>(stored));
        if (stored == 0) { // the document has servers, so it is the database; the old ones must not go now
            outcome.failure = Failure::Database;
            outcome.error = QStringLiteral("The profiles could not be saved to the database.");
            return false;
        }
        // What the subscription has no more would only pile up.
        verdicts.removeIf([&contents](const QHash<QByteArray, QString>::iterator it) { return !contents.contains(it.key()); });

        applyChanges(diff.changes(intake.servers()));
        if (filteredOut > 0) changes += QLatin1Char('\n') + QObject::tr("Filtered out %1 profiles.").arg(filteredOut);
        return true;
    }

    void GroupRefresh::applyChanges(const GroupChanges &plan) {
        applyUpdates(plan.updates);

        QList<int> obsolete;
        for (const int id : plan.obsolete) {
            if (working.contains(id)) kept << id;
            else obsolete << id;
        }
        const auto removal = cleanup->remove(obsolete);
        const QSet<int> deleted(removal.deleted.begin(), removal.deleted.end());
        const QSet<int> spared(removal.spared.begin(), removal.spared.end());
        const auto stillWorking = kept;
        kept += spared;
        keepPlaces(plan.order);

        outcome.added = static_cast<int>(plan.added.size());
        outcome.updated = static_cast<int>(plan.updates.size());
        if (cleared) {
            changes = Listed(plan.added, QStringLiteral("[+]"), QStringLiteral("added"));
            return;
        }
        const auto gone = labelsOf(saved, [&](int id) { return deleted.contains(id); });
        if (plan.added.isEmpty() && plan.updates.isEmpty() && gone.isEmpty() && kept.isEmpty()) {
            changes = QObject::tr("Nothing");
            return;
        }
        const auto count = [this](const QString &text, const QStringList &servers, const QString &sign, const QString &word) {
            if (!servers.isEmpty()) changes += QLatin1Char('\n') + text.arg(QString::number(servers.size()), Listed(servers, sign, word));
        };
        changes.clear();
        count(QObject::tr("Added (%1):\n%2"), plan.added, QStringLiteral("[+]"), QStringLiteral("added"));
        count(QObject::tr("Updated (%1):\n%2"), plan.updated, QStringLiteral("[~]"), QStringLiteral("updated"));
        count(QObject::tr("Deleted (%1):\n%2"), gone, QStringLiteral("[-]"), QStringLiteral("deleted"));
        const auto mention = [this](const QString &text, const QStringList &servers) {
            if (!servers.isEmpty()) changes += QLatin1Char('\n') + text.arg(Listed(servers, QStringLiteral("[=]"), QStringLiteral("kept")));
        };
        mention(QObject::tr("Still in use, so kept instead of deleted:\n%1"), labelsOf(saved, [&](int id) { return spared.contains(id); }));
        mention(QObject::tr("Working, so kept instead of deleted:\n%1"), labelsOf(saved, [&](int id) { return stillWorking.contains(id); }));
    }

    // The new settings go into the old rows, so that whatever refers to a server by its number still finds it.
    void GroupRefresh::applyUpdates(const QList<ServerUpdate> &updates) {
        const auto &profiles = Configs::dataManager->profilesRepo;
        for (const auto &update : updates) {
            replaced << update.savedId;
            carriers << update.arrivedId;
            const auto server = profiles->GetProfile(update.savedId);
            const auto carrier = profiles->GetProfile(update.arrivedId);
            if (server == nullptr || carrier == nullptr) continue;
            server->outbound = carrier->outbound;
            server->outbound->profile_id = server->id; // the user's own login of a VPN is found by this number
            server->name = server->outbound->name;
            if (update.byName) {
                // It may be another server altogether, so what is known about the old one is void.
                server->type = carrier->type;
                server->ClearTestResults();
                server->test_country = carrier->test_country;
                if (server->id == Engine::Lifecycle::ResumeTargetId()) updatedRunning = server->id;
            }
            profiles->Save(server);
        }
    }

    // The subscription's order becomes the group's own. What did not come with it stays about where it was.
    void GroupRefresh::keepPlaces(QList<int> order) const {
        const auto members = group->Profiles();
        const QSet<int> present(members.begin(), members.end());
        const QSet<int> placed(order.begin(), order.end());
        for (qsizetype place = 0; place < before.size(); ++place) {
            const int id = before[place];
            if (present.contains(id) && !placed.contains(id)) order.insert(std::min(place, order.size()), id);
        }
        group->Arrange(order);
        Configs::dataManager->groupsRepo->Save(group);
    }

    void GroupRefresh::settle() {
        cleanup->removeFlagged();
        const auto &rules = filter->countries();
        if (rules.active()) untested = cleanup->applyCountries(rules, verdicts, !tests.countries);
        changes += cleanup->account();

        kept += cleanup->spared();
        outcome.kept = static_cast<int>(kept.size());
        outcome.removed = static_cast<int>(std::ranges::count_if(cleanup->deleted(), [this](int id) { return !carriers.contains(id); }));
        if (cleanup->failed()) {
            outcome.failure = Failure::Database;
            outcome.error = QStringLiteral("Some profiles could not be deleted from the database.");
        }

        group->Resort();
        // Only now: an update that was interrupted has to be repeated.
        group->sub_last_update = QDateTime::currentSecsSinceEpoch();
        Configs::dataManager->groupsRepo->Save(group);
    }

    // ---- What follows ----

    void GroupRefresh::announce() {
        auto &report = outcome.report;
        LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("Change of %1:").arg(group->name) + QLatin1Char('\n') + changes);
        if (report.hasProblems()) LogReport(report);

        if (surface == Surface::Report && report.hasProblems()) {
            OfferLinkedSubscriptions(report);
            show(report);
        }

        cleanup->reconnect();
        reconnectUpdated();
        // An auto selector takes its servers from the group, so the change may concern one that is not in this list.
        Engine::EngineEvents::SubscriptionGroupChanged(group->id, replaced + cleanup->deleted());
        Engine::EngineEvents::SubscriptionFinished(-1, true);
    }

    void GroupRefresh::reconnectUpdated() const {
        if (updatedRunning < 0 || Engine::Lifecycle::ResumeTargetId() != updatedRunning || !Session::RunningUses(updatedRunning)) return;
        const auto server = Configs::dataManager->profilesRepo->GetProfile(updatedRunning);
        if (server == nullptr) return;
        const auto label = server->outbound->titleWithType();
        if (!Configs::Settings().allow_stopping_active_profile) {
            LogForUser(QObject::tr("%1 was changed by the update while running; the change applies on its next start.").arg(label));
            return;
        }
        LogForUser(QObject::tr("%1 was changed by the update; reconnecting with its new settings.").arg(label));
        // The event connects only when nothing runs.
        Engine::Lifecycle::StopRunningProfile(false, true, false, false);
        Engine::EngineEvents::SubscriptionReplacedRunning(updatedRunning);
    }

    void GroupRefresh::startTests() const {
        if (!untested.isEmpty() && tests.countries) {
            LogForUser(QObject::tr("Testing the exit country of %1 profiles of %2 for its country rules. On a large group this takes a while.")
                            .arg(untested.size())
                            .arg(group->name));
            tests.countries(untested); // and the latencies after it, as fewer servers may be left
        } else if (options.url_test && tests.latencies) {
            tests.latencies(cleanup->servers());
        }
    }

    void GroupRefresh::nameGroup() const {
        if (!nameless) return;
        const QUrl address(url);
        for (const auto &offered : {download.info.title, download.fileName, QStringLiteral("Подписка %1").arg(group->id)}) {
            const auto name = offered.simplified();
            if (!isFitName(name, address)) continue;
            const auto old = std::exchange(group->name, name);
            if (Configs::dataManager->groupsRepo->Save(group)) Engine::EngineEvents::GroupsChanged();
            else group->name = old;
            return;
        }
    }

    void GroupRefresh::takeRouting() {
        Routing::ImportForGroup(group->id, download.routing);
    }
}
