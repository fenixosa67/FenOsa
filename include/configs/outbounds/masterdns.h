// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/DnsTunnelServer.h"

namespace Configs {
    // MasterDnsVPN.
    class masterdns : public DnsTunnelServer {
    public:
        // All of them lead to the same server.
        QStringList domains;
        // "socks5" or "tcp", which carries whatever the next server of a chain talks.
        QString mode = QStringLiteral("socks5");
        QString encryption_method = QStringLiteral("xor");
        QString encryption_key;
        bool base64_response = false;
        // Empty and 0 leave these to the core.
        QString upload_compression, download_compression;
        QString balancing_strategy;
        int packet_duplication = 0, setup_packet_duplication = 0;
        int mtu_min_upload = 0, mtu_max_upload = 0;
        int mtu_min_download = 0, mtu_max_download = 0;
        int mtu_test_retries = 0, mtu_test_parallelism = 0;
        QString mtu_test_timeout;
        // Resolvers that let only small packets through are not used.
        bool mtu_auto_remove_low = true;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        // The first domain and how many more there are.
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;

    private:
        // Every program that shares such servers has a link of its own.
        bool readDnst(const QString &link);
        bool readQueryLink(QString text);
        bool readProfileLink(const QString &text);
        bool readConfigLink(const QString &text);
        // One setting of the client's own configuration. False: the server cannot be used.
        bool readClientSetting(const QString &key, const QJsonValue &value, QStringList &unknown);
        bool readMethod(const QString &number);

        [[nodiscard]] QJsonObject settings(bool isForCore) const;
    };

    // MasterDnsVPN itself goes by the place in these lists.
    extern const QStringList masterDnsMethods;
    extern const QStringList masterDnsCompressions;
    extern const QStringList masterDnsStrategies;

    // In the form that DNS has, each once.
    QStringList MasterDnsDomains(const QStringList &names);
} // namespace Configs
