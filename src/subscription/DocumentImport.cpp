// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/DocumentImport.h"

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/subscription/DocumentReader.h"
#include "include/subscription/GroupUpdater.h"
#include "include/subscription/ServerIntake.h"

#include <QCoreApplication>
#include <QUrl>

namespace Subscription {
    namespace {
        QString titleOfReport() { return QCoreApplication::translate("Validation", "Import"); }

        // Without a group there is nowhere to allow the sending of the device ID.
        QString refusalOf(const HwidAnswer &device, bool sentId) {
            if (!sentId && device.required()) {
                return QCoreApplication::translate("Validation", "The server serves its profiles only to apps that send this device's ID (HWID). Add the URL as a subscription, then allow Send HWID for it.");
            }
            if (device.limitReached) return QCoreApplication::translate("Validation", "The server refused this device because the subscription's device limit is reached.");
            if (device.blocked) return QCoreApplication::translate("Validation", "The server blocked this device.");
            return QCoreApplication::translate("Validation", "The server did not accept this device's ID (HWID).");
        }
    }

    UpdateOutcome ImportDocuments(int gid, const QList<NamedDocument> &documents, bool quiet, const QString &emptyReason) {
        ServerIntake intake(gid);
        ImportReport report;
        const ReadingSink sink{.server = [&intake](const std::shared_ptr<Configs::Profile> &server) { intake.add(server); },
                               .report = [&report](const ParseReport &item) { report.add(item); }};
        LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Processing subscription data..."));
        for (const auto &document : documents) ReadDocument(document.body, sink, document.fileName);
        intake.finish();
        LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Process complete, applying..."));

        const auto ids = intake.ids();
        const auto count = static_cast<int>(ids.size());
        report.setImported(count);
        if (const auto lost = static_cast<int>(intake.servers().size()) - count; lost > 0) {
            report.addFatal(QCoreApplication::translate("Validation", "%n profile(s) could not be saved to the database.", nullptr, lost));
        }
        if (count == 0 && !emptyReason.isEmpty()) report.addFatal(emptyReason);
        else if (count == 0 && !report.hasProblems()) report.addFatal(QCoreApplication::translate("Validation", "No profiles were found."));

        // A report has the number of servers in it, so that nobody else needs to tell it.
        const bool troubled = report.hasProblems();
        if (troubled) LogReport(report);
        if (troubled && !quiet) {
            OfferLinkedSubscriptions(report);
            ShowImportReport(titleOfReport(), report);
        }
        Engine::EngineEvents::SubscriptionFinished(count, quiet || troubled);

        UpdateOutcome outcome{.gid = gid};
        if (gid >= 0 && Configs::dataManager->groupsRepo->GetGroup(gid) == nullptr) {
            outcome = UpdateOutcome::groupGone(gid);
        } else if (count == 0) {
            const auto reason = emptyReason.isEmpty() ? report.fatalReasons().value(0, QStringLiteral("No profiles were found.")) : emptyReason;
            outcome = UpdateOutcome::failed(gid, UpdateOutcome::Failure::Empty, reason);
        } else {
            outcome.addedIds = ids;
        }
        outcome.report = std::move(report);
        return outcome;
    }

    UpdateOutcome ImportFrom(const QString &url, int gid, bool quiet) {
        const auto identity = ResolveIdentity(nullptr);
        const auto download = Fetch(url, QUrl(url).host(), identity);
        const bool refused = download.device.refused();
        if (download.ok() && !refused) {
            const auto page = IsWebPage(download.body) ? QCoreApplication::translate("Validation", "The server returned a web page instead of a subscription.") : QString();
            return ImportDocuments(gid, {{.body = download.body}}, quiet, page);
        }

        auto outcome = UpdateOutcome::failed(gid, UpdateOutcome::Failure::Fetch,
                                             refused ? QStringLiteral("The server refused to serve this device (HWID); nothing was imported.")
                                                     : QStringLiteral("Could not download the subscription: %1").arg(download.error));
        const auto reason = refused ? refusalOf(download.device, identity.sendHwid)
                                    : QCoreApplication::translate("Validation", "Could not download the subscription: %1").arg(download.error);
        outcome.report.addFatal(reason);
        if (quiet) { // whoever asked gets the outcome; the log has a failed download already, but not a refusal
            if (refused) LogForUser(reason);
            return outcome;
        }
        LogReport(outcome.report);
        ShowImportReport(titleOfReport(), outcome.report);
        return outcome;
    }

    void LogReport(const ImportReport &report) {
        const auto details = report.details();
        LogForUser(details.isEmpty() ? report.summary() : report.summary() + QLatin1Char('\n') + details);
    }

    void OfferLinkedSubscriptions(ImportReport &report) {
        const auto linked = report.linkedSubscriptions();
        if (linked.isEmpty()) return;
        const auto label = QCoreApplication::translate("Validation", "Add %n linked subscription(s)", nullptr, static_cast<int>(linked.size()));
        report.addAction(label, [linked] {
            for (const auto &subscription : linked) updater()->SubscribeUrl(subscription.url, nullptr, subscription.name);
        });
    }
}
