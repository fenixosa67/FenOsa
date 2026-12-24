// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/V2RayServer.h"

namespace Configs {
    // VLESS as sing-box has it. What only Xray can do with it is in xrayVless.
    class vless : public V2RayServer {
    public:
        // "xtls-rprx-vision" or empty.
        QString flow;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;

    private:
        [[nodiscard]] QString flowProblem() const;
        void dropUselessFlow();
    };
} // namespace Configs
