// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestTarget.h"

#include "include/base/Json.h"
#include "include/configs/ConfigBuild.h"

namespace Engine::Measuring {
    TestTarget TestTarget::shared(const Configs::BuildTestConfigResult &build) {
        TestTarget target;
        target.config = QJsonObject2QString(build.coreConfig, true);
        if (build.isXrayNeeded) target.xrayConfig = QJsonObject2QString(build.xrayConfig, true);
        target.xrayFullConfigs = build.xrayFullConfigs;
        target.xrayDnsStrategy = build.xrayDnsStrategy;
        target.outbounds = build.outboundTags;
        target.profiles = build.tag2entID;
        return target;
    }

    TestTarget TestTarget::ownConfig(int profile, const QString &config) {
        TestTarget target;
        target.config = config;
        target.onlyProfile = profile;
        target.defaultOutbound = true;
        return target;
    }

    TestTarget TestTarget::running() {
        TestTarget target;
        target.runningCore = true;
        return target;
    }

    int TestTarget::profileOf(const std::string &outbound) const {
        return profiles.isEmpty() ? onlyProfile : profiles.value(QString::fromStdString(outbound), -1);
    }

    QList<int> TestTarget::everyProfile() const {
        auto all = profiles.values();
        if (onlyProfile >= 0) all << onlyProfile;
        return all;
    }

    TestBoxes BoxesFor(const QList<std::shared_ptr<Configs::Profile>> &profiles) {
        const auto build = Configs::BuildTestConfig(profiles);
        if (!build->error.isEmpty()) return {build->error, {}};
        TestBoxes boxes;
        for (const auto &[profile, config] : build->fullConfigs.asKeyValueRange()) boxes.targets << TestTarget::ownConfig(profile, config);
        if (!build->outboundTags.isEmpty()) boxes.targets << TestTarget::shared(*build);
        return boxes;
    }
}
