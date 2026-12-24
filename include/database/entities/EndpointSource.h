// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>

namespace Configs {
    // Which address the connection of a profile goes to.
    struct EndpointSource {
        enum class Mode {
            Inherit, // its own, unless the settings name a list of addresses for all profiles
            Own,     // its own in any case
            IpList,  // one from the list `ipListId`
        };

        Mode mode = Mode::Inherit;
        int ipListId = -1;

        [[nodiscard]] QJsonObject ToJson() const;
        static EndpointSource FromJson(const QJsonObject &json);

        bool operator==(const EndpointSource &) const = default;
    };
}
