// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"

namespace Configs {
    class TLS;

    // How the core spells the name of a transport: links and other clients say "websocket" too.
    QString SingBoxTransportType(const QString &type);

    // The raw HTTP header of Xray, which the core's own HTTP transport can stand in for.
    bool AsksForRawHttp(const Wire::LinkIn &link);

    // Which traffic VMess, VLESS and Trojan carry; empty is both kinds.
    inline const QStringList outboundNetworks = {"", "tcp", "udp"};

    // One name or a list of them, as a value of outboundNetworks. An unknown one is reported.
    QString ImportOutboundNetwork(const QJsonValue &value);

    // Xray and Clash take a gRPC name that starts with a slash for the path of the request, which the core cannot do.
    void ReportGrpcCustomPath(const QString &serviceName, const QString &field);

    // Built TLS and a built transport, each made to fit the other.
    QJsonObject TlsForTransport(QJsonObject tls, const QString &transportType);
    QJsonObject TransportForTls(QJsonObject transport, const QJsonObject &tls);

    // What the stream of a server is wrapped in. An empty type and "tcp" mean nothing.
    class Transport {
    public:
        QString type;

        QString host;
        QString path;
        QString method;
        // Names and values in turn.
        QStringList headers;
        QString idle_timeout;
        QString ping_timeout;

        int max_early_data = 0;
        QString early_data_header_name;

        QString service_name;
        bool permit_without_stream = false;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        // Xray writes the length of early data into the path ("/a?ed=2048"), where the core would send it on as text.
        void takeEarlyData();

        // Other clients take an HTTP transport without TLS for the raw HTTP header.
        void writeLink(QUrlQuery &into, bool isTlsOn) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        [[nodiscard]] BuildResult build() const;
        void check(Validation::Issues &into, const TLS &tls) const;

    private:
        [[nodiscard]] bool isNone() const { return type.isEmpty() || type == QLatin1String("tcp"); }
        [[nodiscard]] bool isWebSocketLike() const { return type == QLatin1String("ws") || type == QLatin1String("httpupgrade"); }
    };
}
