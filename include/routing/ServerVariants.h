// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

namespace Routing {
    // The routing of a subscription whose servers do not all have the same one. On its way to the group it is a text like any other
    // routing that a subscription provides.
    struct ServerVariants {
        struct Server {
            QString name;
            int variant = -1; // its place below
        };

        QList<Server> servers;
        QList<QJsonObject> variants; // each as the Happ app writes a routing profile; an empty one has no rules

        [[nodiscard]] QString toText() const;
        static std::optional<ServerVariants> fromText(const QString &text); // none when it is some other text
    };
}
