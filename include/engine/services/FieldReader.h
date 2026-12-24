// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <optional>

namespace Engine {
    // A JSON number without a fraction that fits.
    std::optional<int> WholeNumber(const QJsonValue &value);
    std::optional<qint64> ExactInteger(const QJsonValue &value);

    // Takes the fields of an object one by one, where null is the same as no field. After the first one of a wrong kind there is
    // a problem() and nothing more is read.
    class FieldReader {
    public:
        explicit FieldReader(const QJsonObject &object) : m_object(object) {}

        [[nodiscard]] bool has(const QString &key) const;

        std::optional<QString> text(const QString &key);
        std::optional<bool> flag(const QString &key);
        std::optional<int> number(const QString &key);
        std::optional<QList<int>> profileIds(const QString &key); // each one once

        [[nodiscard]] const QString &problem() const { return m_problem; }

    private:
        std::optional<QJsonValue> take(const QString &key) const;
        void refuse(const QString &key, const QString &expected);

        const QJsonObject m_object;
        QString m_problem;
    };
}
