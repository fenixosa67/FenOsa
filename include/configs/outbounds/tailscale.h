// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/TailscaleState.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    // A node in the user's own Tailscale network. It has no server: what it knows is who runs the network.
    class tailscale : public Server {
    public:
        QString auth_key;
        QString control_url = QStringLiteral("https://controlplane.tailscale.com");
        bool ephemeral = false;
        QString hostname;
        bool accept_routes = false;
        QString exit_node;
        bool exit_node_allow_lan_access = false;
        QStringList advertise_routes;
        bool advertise_exit_node = false;
        // For the DNS of the program's configuration, not for the core's endpoint.
        bool globalDNS = false;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isEndpoint = true, .hasAddress = false}; }
        [[nodiscard]] QString address() const override { return control_url; }
        void setAddress(const QString &address) override { control_url = address; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override { return control_url; }
        [[nodiscard]] SecurityInfo security() const override;
    };

    namespace Checks {
        // A network that the node offers to the others. Offering the whole internet is a setting of its own.
        QString TailscaleRoute(const QString &route);
    }
} // namespace Configs
