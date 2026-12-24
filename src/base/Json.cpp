// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Json.h"

#include <QJsonDocument>

#include <algorithm>
#include <iterator>

QJsonObject QString2QJsonObject(const QString &text) {
    return QJsonDocument::fromJson(text.toUtf8()).object();
}

QString QJsonObject2QString(const QJsonObject &object, bool compact) {
    return QString::fromUtf8(QJsonDocument(object).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented));
}

void AppendAll(QJsonArray &to, const QJsonArray &from) {
    for (const auto value : from) to.append(value);
}

QJsonArray QListStr2QJsonArray(const QList<QString> &texts) {
    QJsonArray array;
    for (const auto &text : texts) {
        if (!QStringView(text).trimmed().isEmpty()) array.append(text);
    }
    return array;
}

QJsonArray QListInt2QJsonArray(const QList<int> &numbers) {
    QJsonArray array;
    std::copy(numbers.cbegin(), numbers.cend(), std::back_inserter(array));
    return array;
}

QList<QString> QJsonArray2QListString(const QJsonArray &array) {
    QList<QString> texts;
    texts.reserve(array.size());
    for (const auto value : array) texts << value.toString();
    return texts;
}

QList<int> QJsonArray2QListInt(const QJsonArray &array) {
    QList<int> numbers;
    numbers.reserve(array.size());
    for (const auto value : array) numbers << value.toInt();
    return numbers;
}
