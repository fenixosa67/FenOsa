// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QUrlQuery>

#include <optional>

#include "include/configs/parts/Part.h"

// Mux of Xray: many streams in one connection, with TCP and UDP ("XUDP") counted apart.
namespace Configs {
    // As the core gets it.
    struct XrayMuxSettings {
        // Streams in a connection. 0 stands for 8, and with -1 TCP goes its own way.
        int concurrency = 8;
        // Only FenOsa's build of Xray knows a limit. 0: none.
        int max_connections = 0;
        // 0 puts UDP into the connections of TCP, -1 gives every flow a connection.
        int xudp_concurrency = 16;
        QString xudp_proxy_udp443 = QStringLiteral("reject");

        // From the program's settings.
        static XrayMuxSettings Preset();
        // "multiplex" in the settings of an outbound. Empty when there is nothing to multiplex.
        [[nodiscard]] QJsonObject Build() const;
    };

    class xrayMultiplex {
    public:
        bool enabled = false;
        bool useDefault = true;
        // What is not set comes from the program's settings.
        std::optional<int> concurrency;
        std::optional<int> maxConnections;
        std::optional<int> xudpConcurrency;
        QString xudpProxyUDP443;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        // The object that Build() of the settings makes, in a configuration of Xray.
        void readMultiplex(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        // `isOnByDefault`: for a server that leaves it to the program.
        [[nodiscard]] QJsonObject build(bool isOnByDefault) const;
        void check(Validation::Issues &into) const;

        [[nodiscard]] bool isOff() const { return !useDefault && !enabled; }

    private:
        [[nodiscard]] bool hasOwnSettings() const;
        void dropOldDefault();
    };
}
