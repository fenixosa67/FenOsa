// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Text.h"

#include <QDateTime>
#include <QFile>
#include <QLocale>
#include <QRandomGenerator>
#include <QTextBoundaryFinder>
#include <QTextStream>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <iterator>

using namespace Qt::StringLiterals;

QString SubStrBefore(const QString &text, const QString &mark) {
    const auto at = text.indexOf(mark);
    return at < 0 ? text : text.first(at);
}

QString SubStrAfter(const QString &text, const QString &mark) {
    const auto at = text.indexOf(mark);
    return at < 0 ? text : text.sliced(at + mark.size());
}

QStringList SplitLines(const QString &text) {
    QStringList lines;
    qsizetype start = 0;
    for (qsizetype i = 0; i <= text.size(); ++i) {
        if (i < text.size() && text.at(i) != u'\n' && text.at(i) != u'\r') continue;
        if (i > start) lines << text.sliced(start, i - start);
        start = i + 1;
    }
    return lines;
}

QStringList SplitAndTrim(const QString &text, const QString &separator, bool keepEmpty) {
    auto parts = text.split(separator);
    for (auto &part : parts) part = part.trimmed();
    if (!keepEmpty) parts.removeAll(QString());
    return parts;
}

QList<QString> QListInt2QListString(const QList<int> &numbers) {
    QList<QString> texts;
    texts.reserve(numbers.size());
    for (const int number : numbers) texts << QString::number(number);
    return texts;
}

QList<int> QStringList2QListInt(const QList<QString> &texts) {
    QList<int> numbers;
    numbers.reserve(texts.size());
    for (const auto &text : texts) numbers << text.toInt();
    return numbers;
}

QByteArray DecodeB64IfValid(const QString &text, QByteArray::Base64Options options) {
    const auto [data, status] = QByteArray::fromBase64Encoding(text.toUtf8(), options | QByteArray::AbortOnBase64DecodingErrors);
    return status == QByteArray::Base64DecodingStatus::Ok ? data : QByteArray();
}

QString GetQueryValue(const QUrlQuery &query, const QString &key, const QString &fallback) {
    const auto value = query.queryItemValue(key, QUrl::FullyDecoded);
    return value.isEmpty() ? fallback : value;
}

QString GetRandomString(int length) {
    constexpr QLatin1StringView alphabet("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
    QString text(std::max(length, 0), Qt::Uninitialized);
    for (auto &character : text) character = alphabet.at(QRandomGenerator::system()->bounded(alphabet.size()));
    return text;
}

QByteArray ReadFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString ReadFileText(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QTextStream(&file).readAll(); // follows a byte order mark
}

QString ReadableSize(const qint64 &bytes) {
    constexpr const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    auto value = static_cast<double>(bytes);
    size_t unit = 0;
    for (; value >= 1024 && unit + 1 < std::size(units); ++unit) value /= 1024;
    return QString::number(value, 'f', 2) + u' ' + QLatin1StringView(units[unit]);
}

namespace {
    struct QuotaText {
        QString number;
        QLatin1StringView unit;
    };

    QuotaText quotaText(qint64 bytes) {
        constexpr const char *units[] = {"B", "KB", "MB", "GB", "TB", "PB", "EB"};
        if (bytes < 1024) return {QString::number(std::max<qint64>(bytes, 0)), QLatin1StringView(units[0])};
        auto value = static_cast<double>(bytes);
        size_t unit = 0;
        QString number;
        do {
            value /= 1024;
            ++unit;
            number = QString::number(value, 'f', value < 10 ? 2 : value < 100 ? 1 : 0);
        } while (number.toDouble() >= 1024 && unit + 1 < std::size(units)); // the rounded number: "1 MB", never "1024 KB"
        if (number.contains(u'.')) {
            while (number.endsWith(u'0')) number.chop(1);
            if (number.endsWith(u'.')) number.chop(1);
        }
        return {number, QLatin1StringView(units[unit])};
    }
}

QString QuotaSize(qint64 bytes) {
    const auto [number, unit] = quotaText(bytes);
    return number + u' ' + unit;
}

QString QuotaUsage(qint64 used, qint64 total) {
    if (total <= 0) return QuotaSize(used) + u" / ∞"_s;
    const auto part = quotaText(used);
    const auto whole = quotaText(total);
    const auto left = part.unit == whole.unit ? part.number : part.number + u' ' + part.unit;
    return left + u" / "_s + whole.number + u' ' + whole.unit;
}

QString ShortDisplayName(const QString &name, int maxCharacters) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, name);
    qsizetype cut = 0; // the last character goes: "…" takes its place
    qsizetype end = 0;
    for (int i = 0; i < maxCharacters && end >= 0 && end < name.size(); ++i) {
        cut = end;
        end = finder.toNextBoundary();
    }
    if (end < 0 || end >= name.size()) return name;
    return name.first(cut).trimmed() + u'…';
}
