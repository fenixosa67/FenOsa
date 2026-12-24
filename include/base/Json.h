// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

QJsonObject QString2QJsonObject(const QString &text); // empty when it is not an object
QString QJsonObject2QString(const QJsonObject &object, bool compact);

void AppendAll(QJsonArray &to, const QJsonArray &from);

QJsonArray QListStr2QJsonArray(const QList<QString> &texts); // blank ones are left out
QJsonArray QListInt2QJsonArray(const QList<int> &numbers);
QList<QString> QJsonArray2QListString(const QJsonArray &array);
QList<int> QJsonArray2QListInt(const QJsonArray &array);
