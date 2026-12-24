// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Collector.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/database/ProfilesRepo.h"

#include <QCoreApplication>

namespace Subscription::Reading {
    Validation::Issue ErrorNote(const QString &message, const QString &field) {
        return {Validation::Severity::Error, field, message, {}};
    }

    Validation::Issue WarningNote(const QString &message, const QString &field) {
        return {Validation::Severity::Warning, field, message, {}};
    }

    bool ReadNoting(Validation::Issues &issues, const std::function<bool()> &read) {
        Configs::ParseDiag::Scope remarks;
        const bool done = read();
        issues << remarks.take();
        return done;
    }

    void NameServer(Configs::Profile &server, const QString &name) {
        if (server.outbound->name.trimmed().isEmpty()) server.outbound->name = name.trimmed();
    }

    Server CustomServer(const QString &kind, const QString &config, const QString &name) {
        auto server = Configs::ProfilesRepo::NewProfile(QStringLiteral("custom"));
        auto *custom = server->Custom();
        custom->type = kind;
        custom->config = config;
        if (!name.isEmpty()) custom->name = name;
        return server;
    }

    void Collector::add(Candidate candidate, const Label &label) {
        auto &issues = candidate.issues;
        if (candidate.isReadable) {
            auto &outbound = *candidate.server->outbound;
            outbound.dropForeign(issues);
            outbound.check(issues);
        } else if (!Validation::HasError(issues)) {
            issues << ErrorNote(QCoreApplication::translate("Validation", "Could not be parsed."));
        }
        const bool accepted = candidate.isReadable && !Validation::HasError(issues);
        const bool isWorthReporting = !accepted || !issues.isEmpty() || !candidate.subscriptions.isEmpty();
        if (isWorthReporting && sink.report) {
            send({.source = label(), .imported = accepted, .issues = std::move(issues), .subscriptions = std::move(candidate.subscriptions)});
        }
        if (accepted) pass(std::move(candidate.server));
    }

    void Collector::refuse(const Label &label, Validation::Issues issues) {
        if (sink.report) send({.source = label(), .issues = std::move(issues)});
    }

    void Collector::remark(const QString &label, Validation::Issues issues, QList<LinkedSubscription> subscriptions) {
        if (sink.report) send({.source = label, .issues = std::move(issues), .document = true, .subscriptions = std::move(subscriptions)});
    }

    void Collector::send(ParseReport report) {
        ++reports;
        sink.report(report);
    }

    void Collector::pass(Server server) {
        ++servers;
        if (servers == 1 && !fileName.isEmpty()) {
            waiting = std::move(server);
            return;
        }
        passWaiting();
        if (sink.server) sink.server(std::move(server));
    }

    void Collector::passWaiting() {
        if (const auto first = std::exchange(waiting, nullptr); first && sink.server) sink.server(first);
    }

    void Collector::finish() {
        if (waiting) NameServer(*waiting, fileName);
        passWaiting();
    }
}
