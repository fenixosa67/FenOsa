// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/FieldReader.h"

#include <QJsonArray>

#include <cmath>
#include <limits>

namespace Engine {
    std::optional<qint64> ExactInteger(const QJsonValue &value) {
        constexpr double largestExact = 9007199254740992.0; // 2^53
        const double number = value.toDouble();
        if (!value.isDouble() || std::trunc(number) != number || std::abs(number) > largestExact) return std::nullopt;
        return static_cast<qint64>(number);
    }

    std::optional<int> WholeNumber(const QJsonValue &value) {
        const auto number = ExactInteger(value);
        if (!number || *number < std::numeric_limits<int>::min() || *number > std::numeric_limits<int>::max()) return std::nullopt;
        return static_cast<int>(*number);
    }

    bool FieldReader::has(const QString &key) const {
        const auto value = m_object.value(key);
        return !value.isUndefined() && !value.isNull();
    }

    std::optional<QJsonValue> FieldReader::take(const QString &key) const {
        if (!m_problem.isEmpty() || !has(key)) return std::nullopt;
        return m_object.value(key);
    }

    void FieldReader::refuse(const QString &key, const QString &expected) {
        m_problem = QStringLiteral("\"%1\" must be %2").arg(key, expected);
    }

    std::optional<QString> FieldReader::text(const QString &key) {
        const auto value = take(key);
        if (!value) return std::nullopt;
        if (value->isString()) return value->toString();
        refuse(key, QStringLiteral("a string"));
        return std::nullopt;
    }

    std::optional<bool> FieldReader::flag(const QString &key) {
        const auto value = take(key);
        if (!value) return std::nullopt;
        if (value->isBool()) return value->toBool();
        refuse(key, QStringLiteral("true or false"));
        return std::nullopt;
    }

    std::optional<int> FieldReader::number(const QString &key) {
        const auto value = take(key);
        if (!value) return std::nullopt;
        const auto number = WholeNumber(*value);
        if (!number) refuse(key, QStringLiteral("an integer"));
        return number;
    }

    std::optional<QList<int>> FieldReader::profileIds(const QString &key) {
        const auto value = take(key);
        if (!value) return std::nullopt;
        bool isList = value->isArray();
        QList<int> ids;
        for (const auto &item : value->toArray()) {
            const auto id = WholeNumber(item);
            if (!id || *id < 0) {
                isList = false;
                break;
            }
            if (!ids.contains(*id)) ids << *id;
        }
        if (isList) return ids;
        refuse(key, QStringLiteral("an array of profile ids"));
        return std::nullopt;
    }
}
