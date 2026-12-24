// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ImportReport.h"

#include "include/validation/ValidationText.h"

#include <algorithm>

namespace Subscription {
    using Validation::Severity;

    namespace {
        // "a: b", or only the part that is there.
        QString labelled(const QString &label, const QString &text) {
            return label.isEmpty() ? text : label + QStringLiteral(": ") + text;
        }

        // Which server a remark is about and what value it refuses.
        QString exampleOf(const QString &source, const QString &value) {
            constexpr qsizetype longest = 64;
            if (value.isEmpty()) return source;
            const auto cut = value.size() > longest ? value.first(longest) + QChar(0x2026) : value;
            const auto quoted = QLatin1Char('"') + cut + QLatin1Char('"');
            return source.isEmpty() ? quoted : source + QStringLiteral(" (") + quoted + QLatin1Char(')');
        }

        QString rendered(const ImportReport::Line &line) {
            const auto tag = line.severity == Severity::Error ? ValidationText::tr("[error]") : ValidationText::tr("[warning]");
            const auto text = labelled(line.field, line.message);
            const auto count = QString::number(line.count);
            const auto examples = line.examples.join(QStringLiteral(", "));
            const auto body = line.count <= 1 ? (examples.isEmpty() ? text : ValidationText::tr("%1 (%2)").arg(text, examples))
                              : examples.isEmpty() ? ValidationText::tr("%1 (%2×)").arg(text, count)
                                                   : ValidationText::tr("%1 (%2×, e.g. %3)").arg(text, count, examples);
            return tag + QLatin1Char(' ') + body;
        }
    }

    void ImportReport::add(const ParseReport &report) {
        if (!report.document) {
            if (!report.imported) ++refused;
            else if (!report.issues.isEmpty()) ++doubtful;
        }
        for (const auto &issue : report.issues) {
            // An error of the document itself is why servers are missing, not a remark about one of them.
            if (report.document && issue.severity == Severity::Error) addFatal(labelled(report.source, labelled(issue.field, issue.message)));
            else remark(report.source, issue);
        }
        for (const auto &subscription : report.subscriptions) {
            const auto known = std::ranges::find(linked, subscription.url, &LinkedSubscription::url);
            if (known == linked.end()) linked << subscription;
        }
    }

    void ImportReport::remark(const QString &source, const Validation::Issue &issue) {
        constexpr qsizetype mostExamples = 3;
        const RemarkKey key{static_cast<int>(issue.severity), issue.field, issue.message};
        const auto place = places.value(key, remarks.size());
        if (place == remarks.size()) {
            places.insert(key, place);
            remarks.append({issue.severity, issue.field, issue.message});
        }
        auto &line = remarks[place];
        ++line.count;
        if (line.examples.size() == mostExamples) return;
        const auto example = exampleOf(source, issue.value);
        if (!example.isEmpty() && !line.examples.contains(example)) line.examples << example;
    }

    void ImportReport::addFatal(const QString &reason) {
        const auto text = reason.trimmed();
        if (!text.isEmpty() && !fatal.contains(text)) fatal << text;
    }

    bool ImportReport::hasProblems() const {
        return refused > 0 || doubtful > 0 || !fatal.isEmpty() || !remarks.isEmpty();
    }

    bool ImportReport::hasErrors() const {
        return refused > 0 || !fatal.isEmpty() ||
               std::ranges::find(remarks, Severity::Error, &Line::severity) != remarks.end();
    }

    QString ImportReport::summary() const {
        QStringList numbers{ValidationText::tr("Imported %n profile(s).", nullptr, taken)};
        if (refused > 0) numbers << ValidationText::tr("%n could not be imported.", nullptr, refused);
        if (doubtful > 0) numbers << ValidationText::tr("%n imported with warnings.", nullptr, doubtful);
        return (QStringList{numbers.join(QLatin1Char(' '))} + fatal).join(QLatin1Char('\n'));
    }

    QList<ImportReport::Line> ImportReport::lines() const {
        auto sorted = remarks;
        std::ranges::stable_partition(sorted, [](const Line &line) { return line.severity == Severity::Error; });
        return sorted;
    }

    QString ImportReport::details(int maxLines) const {
        QStringList text;
        for (const auto &line : lines().first(qBound(qsizetype(0), qsizetype(maxLines), remarks.size()))) text << rendered(line);
        if (const auto hidden = remarks.size() - text.size(); hidden > 0) {
            text << ValidationText::tr("…and %n more", nullptr, static_cast<int>(hidden));
        }
        return text.join(QLatin1Char('\n'));
    }
}
