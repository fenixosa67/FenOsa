// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/vpn/VpnEndpoints.h"

#include "include/api/RPC.h"
#include "include/configs/common/Protocols.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineText.h"
#include "include/engine/Lifecycle.h"

#include <QMutex>
#include <QMutexLocker>
#include <QObject>

#include <algorithm>

namespace Stats {
    namespace {
        QMutex endpointOwnersMutex;
        QMap<QString, int> endpointOwners;

        QStringList listOf(const std::vector<std::string> &values) {
            QStringList list;
            for (const auto &value : values) {
                if (const QString text = QString::fromStdString(value).trimmed(); !text.isEmpty()) list << text;
            }
            return list;
        }

        // Servers send them in any case and some with a dot at the end. A dot alone stands for all domains.
        QStringList domainsOf(const std::vector<std::string> &values) {
            QStringList domains;
            for (QString domain : listOf(values)) {
                if (domain != QLatin1String(".")) {
                    while (domain.endsWith(u'.')) domain.chop(1);
                }
                domain = domain.toLower();
                if (!domain.isEmpty() && !domains.contains(domain)) domains << domain;
            }
            return domains;
        }

        std::shared_ptr<Configs::Profile> profileOf(int id) {
            return id >= 0 && Configs::dataManager != nullptr ? Configs::dataManager->profilesRepo->GetProfile(id) : nullptr;
        }
    }

    void SetVpnEndpointProfiles(const QMap<QString, int> &tagToProfileID) {
        const QMutexLocker lock(&endpointOwnersMutex);
        endpointOwners = tagToProfileID;
    }

    int VpnEndpointProfileID(const QString &tag) {
        const QMutexLocker lock(&endpointOwnersMutex);
        return endpointOwners.value(tag, -1);
    }

    QString VpnEndpointDisplayName(const QString &tag) {
        const auto owner = profileOf(VpnEndpointProfileID(tag));
        return owner != nullptr && owner->outbound != nullptr ? owner->outbound->shownName() : tag;
    }

    std::shared_ptr<Configs::Profile> VpnExitEndpoint(const std::shared_ptr<Configs::Profile> &ent) {
        auto exit = ent;
        if (exit != nullptr && exit->type == QLatin1String("chain")) {
            // Its list goes from this computer outwards.
            const auto *chain = exit->Chain();
            exit = chain != nullptr && !chain->list.isEmpty() ? profileOf(chain->list.last()) : nullptr;
        }
        const bool isEndpoint = exit != nullptr && Configs::Protocols::Is(exit->type, Configs::Protocols::VpnEndpoint);
        return isEndpoint ? exit : nullptr;
    }

    QString VpnStateText(const QString &state) {
        if (state.isEmpty()) return QObject::tr("Unknown");
        if (state == QLatin1String("connecting")) return QObject::tr("Connecting…");
        if (state == QLatin1String("auth-pending")) return QObject::tr("Waiting for sign-in");
        if (state == QLatin1String("connected")) return QObject::tr("Connected");
        if (state == QLatin1String("error")) return QObject::tr("Error");
        return state;
    }

    QString VpnExitStateText(const QString &state, const QString &error) {
        if (state == QLatin1String("connecting")) return EngineText::tr("Connecting");
        if (state == QLatin1String("auth-pending")) return EngineText::tr("Waiting for authentication");
        if (state == QLatin1String("connected")) return EngineText::tr("Connect OK");
        if (state != QLatin1String("error")) return state;
        const QString text = EngineText::tr("Tunnel error");
        return error.isEmpty() ? text : text + ": " + error;
    }
}
