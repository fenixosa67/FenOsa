// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    // The core wants the "=" at the end.
    QString MieruTrafficPattern(const QString &pattern);
    // Ranges only: a single port is "9000-9000" there.
    QString MieruServerPorts(const QString &ports);
    // Ports and ranges, each with "/TCP" or "/UDP" behind it or without.
    QString MieruPortBindings(const QString &bindings);
}

namespace Configs {
    struct MieruPort {
        // Or a range, "9000-9010".
        QString port;
        // "TCP", "UDP" or empty.
        QString protocol;
    };

    // One server may listen on many ports at once, on some with TCP and on others with UDP.
    class mieru : public Server {
    public:
        QString transport = QStringLiteral("TCP");
        QString username, password;
        QString multiplexing, handshake_mode;
        // Of UDP. 0 is mieru's own.
        int mtu = 0;
        // Protobuf in base64: how the first packets are disguised.
        QString traffic_pattern;
        // "9000-9010,9020-9030": more ports for `transport`.
        QString server_ports;
        // "8964/UDP,9000-9010": ports with a protocol of their own.
        QString port_bindings;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        void moveTo(const QString &address, int port) override;
        [[nodiscard]] ServerTraits traits() const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    private:
        bool readConfiguration(const QString &link);
        void takeName(const QString &profile);
        void takePorts(const QList<MieruPort> &ports);
        void writePorts(QJsonObject &into) const;
    };
} // namespace Configs
