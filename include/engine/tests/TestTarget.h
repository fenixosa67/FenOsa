// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <memory>
#include <string>

namespace Configs {
    class BuildTestConfigResult;
    class Profile;
}

namespace Engine::Measuring {
    // One test box of the core: a configuration, and which profiles its outbounds stand for.
    struct TestTarget {
        QString config;
        QString xrayConfig;
        QStringList xrayFullConfigs;
        QString xrayDnsStrategy;

        QStringList outbounds;
        QMap<QString, int> profiles; // by outbound

        // Without outbounds the box is there for this profile alone, which has a full configuration of its own.
        int onlyProfile = -1;
        bool defaultOutbound = false;
        bool runningCore = false; // no new box at all, the connection that is up

        // The box that all profiles without a full configuration share.
        static TestTarget shared(const Configs::BuildTestConfigResult &build);
        static TestTarget ownConfig(int profile, const QString &config);
        static TestTarget running();

        // -1: the box has no such outbound.
        [[nodiscard]] int profileOf(const std::string &outbound) const;
        [[nodiscard]] QList<int> everyProfile() const;

        // The fields that the requests for all kinds of tests have.
        template <typename Request>
        void describeTo(Request &request) const {
            request.config = config.toStdString();
            request.use_default_outbound = defaultOutbound;
            request.need_xray = !xrayConfig.isEmpty();
            request.xray_config = xrayConfig.toStdString();
            request.xray_outbound_dns_strategy = xrayDnsStrategy.toStdString();
            for (const auto &outbound : outbounds) request.outbound_tags.push_back(outbound.toStdString());
            for (const auto &full : xrayFullConfigs) request.xray_full_configs.push_back(full.toStdString());
        }
    };

    struct TestBoxes {
        QString error;
        QList<TestTarget> targets;
    };

    // One for every profile with a full configuration of its own, and one for all the others together.
    TestBoxes BoxesFor(const QList<std::shared_ptr<Configs::Profile>> &profiles);
}
