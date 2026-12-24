// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterOutcomes.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/subscription/Outcome.h"
#include "include/validation/Validation.h"

#include <QJsonArray>
#include <QUrl>

namespace RemoteApi::Outcomes {
    namespace {
        using Failure = Subscription::UpdateOutcome::Failure;

        constexpr int skippedEntriesTold = 5;

        QString nothingImported(const Subscription::UpdateOutcome &outcome) {
            const auto summary = outcome.report.summary().trimmed();
            const auto details = outcome.report.details(skippedEntriesTold).trimmed();
            const auto text = summary.isEmpty() ? whyFailed(outcome) : summary;
            return details.isEmpty() ? text : text + u'\n' + details;
        }
    }

    QString whyFailed(const Subscription::UpdateOutcome &outcome) {
        if (!outcome.error.isEmpty()) return outcome.error;
        switch (outcome.failure) {
            case Failure::NoGroup:
                return QStringLiteral("The group no longer exists or is archived");
            case Failure::Fetch:
                return QStringLiteral("The download failed");
            case Failure::Empty:
                return QStringLiteral("No usable profile was found");
            case Failure::Database:
                return QStringLiteral("FenOsa could not save the result");
            case Failure::Internal:
            case Failure::None:
                break;
        }
        return QStringLiteral("The update failed");
    }

    Response failed(const Subscription::UpdateOutcome &outcome, const QString &message) {
        if (outcome.failure == Failure::Fetch) return Response::Error(502, QStringLiteral("fetch_failed"), message);
        if (outcome.failure == Failure::Empty) return Response::Error(422, QStringLiteral("nothing_imported"), message);
        if (outcome.failure != Failure::NoGroup) return Answers::internal(message);
        const auto group = Configs::dataManager->groupsRepo->GetGroup(outcome.gid);
        const bool isArchived = group != nullptr && group->archive;
        return isArchived ? Response::Error(409, QStringLiteral("group_archived"), message) : Answers::notFound(message);
    }

    QJsonObject ofUpdate(const Subscription::UpdateOutcome &outcome) {
        if (!outcome.ok()) return {{"ok", false}, {"error", whyFailed(outcome)}};
        return {{"ok", true}, {"added", outcome.added}, {"updated", outcome.updated}, {"removed", outcome.removed}, {"kept", outcome.kept}};
    }

    Response ofImport(const Subscription::UpdateOutcome &outcome) {
        if (outcome.failure == Failure::Empty) return failed(outcome, nothingImported(outcome));
        if (!outcome.ok()) return failed(outcome, whyFailed(outcome));

        const auto &report = outcome.report;
        QJsonArray ids;
        for (const int id : outcome.addedIds) ids << id;
        QJsonArray issues;
        for (const auto &line : report.lines()) {
            const bool isError = line.severity == Validation::Severity::Error;
            issues << QJsonObject{
                {"severity", isError ? QStringLiteral("error") : QStringLiteral("warning")},
                {"field", line.field},
                {"message", line.message},
                {"count", line.count},
                {"examples", QJsonArray::fromStringList(line.examples)},
            };
        }
        return Response::Ok(QJsonObject{
            {"group", outcome.gid},
            {"imported", report.imported()},
            {"profile_ids", ids},
            {"failed", report.failed()},
            {"warned", report.warned()},
            {"issues", issues},
            {"errors", QJsonArray::fromStringList(report.fatalReasons())},
        });
    }

    bool isWebAddress(const QString &text) {
        const QUrl url(text, QUrl::StrictMode);
        const auto scheme = url.scheme().toLower();
        const bool isWeb = scheme == QLatin1String("http") || scheme == QLatin1String("https");
        return url.isValid() && !url.host().isEmpty() && isWeb;
    }
}
