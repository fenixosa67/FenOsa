// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

// "vpn://…" links, in which AmneziaVPN and others hand on whole configs.
namespace Subscription::Reading {
    struct EnclosedConfig {
        QByteArray text;
        // For the server in it.
        QString name;
    };

    struct AmneziaExport {
        QString name;
        QList<EnclosedConfig> configs;
        // Why it cannot be opened.
        QString problem;
    };

    AmneziaExport OpenAmneziaLink(const QString &link);
}
