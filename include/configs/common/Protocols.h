// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <span>
#include <string_view>

#include <QLatin1StringView>
#include <QStringList>
#include <QStringView>

namespace Configs {
    class Server;
}

// The types of servers the program knows.
namespace Configs::Protocols {
    enum Flag : unsigned {
        Serverless = 1U << 0,  // has no server with an address of its own
        VpnEndpoint = 1U << 1, // a VPN with a sign-in, which gives addresses and routes
        DnsTunnel = 1U << 2,
        Composite = 1U << 3,   // made of other profiles
        RunsProgram = 1U << 4,
    };

    struct ProtocolInfo {
        // Saved with every profile and known to users of the API, so neither ever changes.
        std::string_view id{};
        std::string_view alias{};
        Server *(*create)() = nullptr;
        unsigned flags = 0;
        // What it is called in links, in configurations of sing-box and in those of Clash. Each list is
        // separated by spaces.
        std::string_view links{};
        std::string_view singBox{};
        std::string_view clash{};
        // Why it is not taken from others; marked for translation in the context "Validation".
        const char *foreignRefusal = nullptr;
        // The id that keeps it out of a subscription; empty when nothing does.
        std::string_view excludedBy = id;

        [[nodiscard]] constexpr bool has(Flag flag) const { return (flags & flag) != 0; }
        [[nodiscard]] QLatin1StringView Id() const { return QLatin1StringView(id); }
    };

    std::span<const ProtocolInfo> All();

    // By id or alias.
    const ProtocolInfo *Find(QStringView type);
    bool Is(QStringView type, Flag flag);
    // An alias becomes the id, anything else stays.
    QString Canonical(const QString &type);

    // By what stands before the "://".
    const ProtocolInfo *ForLink(std::string_view link);
    const ProtocolInfo *ForSingBox(QStringView type);
    const ProtocolInfo *ForClash(std::string_view type);

    // The types that a group leaves out when it leaves out this one; none when it cannot.
    QStringList ExcludedWith(QStringView id);
} // namespace Configs::Protocols
