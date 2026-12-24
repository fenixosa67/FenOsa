// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteRule.h"

#include <QJsonValue>

#include <variant>

namespace Configs {
    // One line of the table from which rules are saved, written for the core, edited and checked. The action and the outbound have no
    // member, since they are not like the others.
    struct RouteRuleAttribute {
        using Check = QString (*)(const QString &value, Validation::Severity &severity);
        using Write = QJsonValue (*)(const QString &value, bool forView);

        QString name;
        std::variant<std::monostate, bool RouteRule::*, QString RouteRule::*, QStringList RouteRule::*> member;
        const char *column = nullptr; // where it is saved: a flag as 0 or 1, a list as JSON
        QStringList scope;            // the actions it is for; empty: any
        QString needs;                // left out without this one
        QStringList choices;          // the editor offers these
        QStringList alsoValid;        // and these are fine too
        QString unset;                // means nothing, as an empty text does
        Check check = nullptr;        // of a trimmed value that is not empty; an error unless it says otherwise
        Write write = nullptr;        // makes JSON of such a value; as text without it. Undefined: left out
        bool onMac = true;

        template<typename Value, typename Rule>
        [[nodiscard]] auto *field(Rule &rule) const {
            const auto *place = std::get_if<Value RouteRule::*>(&member);
            return place ? &(rule.**place) : nullptr;
        }

        [[nodiscard]] static const RouteRuleAttribute *find(const QString &name);
    };

    inline bool isBlank(QStringView text) { return text.trimmed().isEmpty(); }

    // The checks of the table, by what they are of.
    namespace RuleChecks {
        using Validation::Severity;

        QString Domain(const QString &value, Severity &severity);
        QString Regex(const QString &value, Severity &severity);
        QString Address(const QString &value, Severity &severity);
        QString SourcePort(const QString &value, Severity &severity);
        QString Port(const QString &value, Severity &severity);
        QString PortRange(const QString &value, Severity &severity);
        QString ProcessName(const QString &value, Severity &severity);
        QString ProcessPath(const QString &value, Severity &severity);
        QString RuleSet(const QString &value, Severity &severity);
        QString OverrideAddress(const QString &value, Severity &severity);
        QString OverridePort(const QString &value, Severity &severity);
        QString Delay(const QString &value, Severity &severity);
        QString SpoofedHost(const QString &value, Severity &severity);
    }
}
