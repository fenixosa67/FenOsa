// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

class QUrlQuery;

// Put before a line of numbers and arrows so that right-to-left languages do not turn it around.
inline const QString UNICODE_LRO = QString(QChar(0x202D));

template<typename Number>
QString Int2String(Number number) {
    return QString::number(number);
}

// Both give the whole text back when `mark` is not in it.
QString SubStrBefore(const QString &text, const QString &mark);
QString SubStrAfter(const QString &text, const QString &mark);

// Without empty lines.
QStringList SplitLines(const QString &text);
QStringList SplitAndTrim(const QString &text, const QString &separator, bool keepEmpty = true);

QList<QString> QListInt2QListString(const QList<int> &numbers);
QList<int> QStringList2QListInt(const QList<QString> &texts); // 0 for what is not a number

// Empty when the text is not Base64 through and through.
QByteArray DecodeB64IfValid(const QString &text, QByteArray::Base64Options options = QByteArray::Base64Encoding);

QString GetQueryValue(const QUrlQuery &query, const QString &key, const QString &fallback = {});

// Letters and digits from the system's secure source: these become passwords of local ports.
QString GetRandomString(int length);

QByteArray ReadFile(const QString &path);
QString ReadFileText(const QString &path);

QString ReadableSize(const qint64 &bytes); // "1.50 GiB"
QString QuotaSize(qint64 bytes);           // "3.22 GB", "5 GB": as providers write it, 1 GB = 1024 MB
QString QuotaUsage(qint64 used, qint64 total); // "3.22 / 5 GB"; no total: "3.22 GB / ∞"

// Counts characters as a person does: a flag is one and is never cut in half.
QString ShortDisplayName(const QString &name, int maxCharacters = 15);
