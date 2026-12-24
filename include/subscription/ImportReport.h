// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/ParseReport.h"

#include <QMap>
#include <QStringList>

#include <functional>
#include <tuple>

namespace Subscription {
    // What an import brought, for a person to read. The same remark about many servers is one line with a count.
    class ImportReport {
    public:
        struct Line {
            Validation::Severity severity;
            QString field;
            QString message;
            int count = 0;
            // A few of the servers it is about, with the refused value.
            QStringList examples;
        };

        // A button under the report. It runs on the interface thread.
        struct Action {
            QString label;
            std::function<void()> run;
        };

        void add(const ParseReport &report);

        // Why the whole import fell short.
        void addFatal(const QString &reason);

        void setImported(int count) { taken = count; }
        void addAction(const QString &label, std::function<void()> run) { buttons.append({label, std::move(run)}); }

        [[nodiscard]] int imported() const { return taken; }
        [[nodiscard]] int failed() const { return refused; }
        [[nodiscard]] int warned() const { return doubtful; }

        // Whether there is anything to say besides the number of servers.
        [[nodiscard]] bool hasProblems() const;
        [[nodiscard]] bool hasErrors() const;

        // The numbers in one line, then the fatal reasons, one per line.
        [[nodiscard]] QString summary() const;

        // The remarks as text, errors first.
        [[nodiscard]] QString details(int maxLines = 50) const;

        // The remarks, errors first.
        [[nodiscard]] QList<Line> lines() const;

        [[nodiscard]] const QStringList &fatalReasons() const { return fatal; }
        [[nodiscard]] const QList<Action> &actions() const { return buttons; }
        [[nodiscard]] const QList<LinkedSubscription> &linkedSubscriptions() const { return linked; }

    private:
        using RemarkKey = std::tuple<int, QString, QString>;

        void remark(const QString &source, const Validation::Issue &issue);

        int taken = 0;
        int refused = 0;
        int doubtful = 0;
        QStringList fatal;
        // In the order they first came up, and where each one is.
        QList<Line> remarks;
        QMap<RemarkKey, qsizetype> places;
        QList<Action> buttons;
        QList<LinkedSubscription> linked;
    };

    // Shows the report in a window that does not block the others; one with the same title is updated in place.
    // Without an interface it goes to the log. May be called from any thread.
    void ShowImportReport(const QString &title, const ImportReport &report);
}
