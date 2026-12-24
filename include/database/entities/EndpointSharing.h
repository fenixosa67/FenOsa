// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

// A shared routing profile carries its endpoints as whole server profiles without keys and passwords.
namespace Configs {
    class Profile;

    // What to do with those that are not here yet.
    enum class SharedEndpoints {
        Skip,   // leave all endpoints out
        Count,  // only find out how many server profiles would be added
        Create, // add them to the current group
    };

    class EndpointAdoption {
    public:
        EndpointAdoption(SharedEndpoints mode, QStringList &notes) :
            mode(mode), notes(notes) {}

        void run(const QJsonArray &endpoints);

        QList<int> ids; // the profiles here
        QList<int> withInnerHops;
        QHash<int, int> localIds; // of the numbers where it was shared, inner hops included
        int added = 0;            // server profiles, or how many it would be

    private:
        using Hops = QHash<int, int>;

        void adopt(const QJsonObject &entry);
        std::optional<int> profileFor(const QJsonObject &config, const Hops *hops);
        int existingOrNew(const std::shared_ptr<Profile> &profile);
        void take(int shared, int local, bool innerHops, const Hops &hops);
        // While counting, a profile that would be added has a number that none has, and the same one for the same server.
        [[nodiscard]] bool isImagined(int id) const;

        const SharedEndpoints mode;
        QStringList &notes;
        QHash<QString, int> imagined;
    };
}
