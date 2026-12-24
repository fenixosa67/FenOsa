// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/HostPresence.hpp"

#include "FenOsaVersion.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

namespace Sys::HostPresence {
    Holder Holder::self(const QString &dataDir) {
        return {QCoreApplication::applicationPid(), QCoreApplication::applicationDirPath(), dataDir, QStringLiteral(FENOSA_VERSION),
                QDateTime::currentSecsSinceEpoch()};
    }

    Holder Holder::fromJson(const QByteArray &json) {
        const auto note = QJsonDocument::fromJson(json.trimmed()).object();
        return {note[u"pid"].toInteger(), note[u"install_dir"].toString(), note[u"data_dir"].toString(), note[u"version"].toString(),
                note[u"started"].toInteger()};
    }

    QByteArray Holder::toJson() const {
        const QJsonObject note{
            {QStringLiteral("pid"), pid},
            {QStringLiteral("install_dir"), installDir},
            {QStringLiteral("data_dir"), dataDir},
            {QStringLiteral("version"), version},
            {QStringLiteral("started"), started},
        };
        return QJsonDocument(note).toJson(QJsonDocument::Compact);
    }

    QString Holder::named() const {
        return pid > 0 ? QStringLiteral("PID %1, data dir %2").arg(pid).arg(dataDir) : QStringLiteral("its PID is unknown");
    }
}
