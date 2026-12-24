// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Configs {
    // What traffic leaves through in the end: the chosen server itself, or WARP reached by way of
    // that server.
    enum class ExitThrough { Server, Warp };

    // Stands for the WARP exit where a list expects the id of a profile. Saved statistics use it.
    inline constexpr int warpProfileID = -2408;

    // The exit as the settings store it; anything unknown is the server.
    inline ExitThrough ExitOf(const QString &stored) {
        return stored == QLatin1String("warp") ? ExitThrough::Warp : ExitThrough::Server;
    }
    inline QString ExitValue(ExitThrough exit) {
        return exit == ExitThrough::Warp ? QStringLiteral("warp") : QStringLiteral("server");
    }

    // The name to show; the server has its own.
    inline QString ExitName(ExitThrough exit) {
        return exit == ExitThrough::Warp ? QStringLiteral("WARP") : QString();
    }

    inline ExitThrough ExitOfProfileID(int id) {
        return id == warpProfileID ? ExitThrough::Warp : ExitThrough::Server;
    }
} // namespace Configs
