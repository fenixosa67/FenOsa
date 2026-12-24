// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <optional>

#include "include/configs/common/DnsTunnel.h"
#include "include/configs/common/ResolverSource.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    // What the tunnels through DNS have in common: they only ever talk to resolvers and have no address of their own.
    class DnsTunnelServer : public Server {
    public:
        ResolverSource resolvers;

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] ServerTraits traits() const override { return {.hasAddress = false}; }

    protected:
        // The flavor says what kinds of resolvers a tunnel can ask.
        void takeResolvers(QStringList lines, ResolverFlavor flavor);
        // As the core gets them.
        [[nodiscard]] ResolverBuild builtResolvers(ResolverFlavor flavor) const;
        // One bad line is enough to say.
        void checkResolvers(Validation::Issues &into, const Validation::Rule &line) const;

        // A dnst:// link. Says so when it cannot be read.
        static std::optional<DnstLink> openDnst(const QString &link);
        static bool isTooLong(const QString &link);
    };

    // Names of modes, methods and the like, which people write in any case.
    inline QString LowerName(const QString &text) { return text.trimmed().toLower(); }

    // The core takes nothing shorter than a millisecond.
    inline Validation::Rule TunnelDuration() { return Validation::Rules::Duration({.minNs = 1'000'000}); }
} // namespace Configs
