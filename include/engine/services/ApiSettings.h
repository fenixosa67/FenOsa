// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"

#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

// The settings that the control API reads and writes. It has names and units of its own, which stay when the inside changes.
namespace Engine {
    struct ApiSetting {
        QString name;
        QStringList saved; // the names in the database of what write() may change
        std::function<QJsonValue(const Configs::SettingsValues &)> read;
        // Why the value cannot be taken, in words for the client; empty if it can.
        std::function<QString(const QJsonValue &)> problem;
        std::function<void(Configs::SettingsValues &, const QJsonValue &)> write;
    };

    const std::vector<ApiSetting> &ApiSettings();
    const ApiSetting *FindApiSetting(const QString &name);
}
