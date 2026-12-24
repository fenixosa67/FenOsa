// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Owner.h"

#include "include/engine/headless/InstanceClient.h"
#include "include/engine/headless/preflight/Checks.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace Headless::Preflight {
    void Owner::askStatus(const QDir &dataFolder) {
        InstanceClient client(dataFolder, ownerAnswerMs);
        if (!client.ask(QByteArrayLiteral("HEALTH"))) return;
        const auto status = QJsonDocument::fromJson(client.answer()).object();
        const auto api = status.value(QStringLiteral("api"));
        const auto sender = status.value(QStringLiteral("pid")).toInteger();
        const bool isSomebodyElse = sender > 0 && sender != pid;
        if (!api.isObject() || isSomebodyElse) return;

        hasStatus = true;
        const auto apiText = [&](const char *name) { return api.toObject().value(QLatin1String(name)).toString(); };
        apiState = apiText("state");
        apiListen = apiText("listen");
        apiError = apiText("error");

        connection = status.value(QStringLiteral("state")).toString();
        usesPorts = QStringList{QStringLiteral("connecting"), QStringLiteral("running"), QStringLiteral("stopping")}.contains(connection);
        // The first is the wish of the user. A profile can run Tun without it: one that was started before, or one with its own config.
        const bool tun = status.value(QStringLiteral("tun")).toBool() || status.value(QStringLiteral("tun_running")).toBool();
        runsTun = usesPorts && tun;
    }

    bool Owner::hasApi() const {
        return apiState == QLatin1String("listening") || apiState == QLatin1String("address_missing");
    }
} // namespace Headless::Preflight
