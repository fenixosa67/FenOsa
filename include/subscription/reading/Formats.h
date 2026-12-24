// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QJsonDocument>

#include <string_view>

// Telling what a document is by its looks.
namespace Subscription::Reading {
    enum class JsonFormat {
        XrayConfig,
        XrayConfigs,
        XrayOutbounds,
        XrayOutbound,
        SingBoxConfig,
        SingBoxOutbounds,
        SingBoxOutbound,
        Sip008,
        Sip008Servers,
        TrustTunnel,
        Clash,
        Unknown,
    };

    JsonFormat FormatOf(const QJsonDocument &json);

    enum class TextFormat {
        Clash,
        WireGuard,
        OpenVpn,
        AnyConnectXml,
        OpenConnect,
        // One link or several, one per line.
        Links,
    };

    TextFormat FormatOf(std::string_view text);

    // Two sections of an INI file; also asked about configs inside the exports of other apps.
    bool IsWireGuard(std::string_view text);

    // Whether a text that is no valid JSON was meant to be: an INI file begins with '[' too.
    bool IsMeantAsJson(std::string_view text);

    // The document itself if it is Base64, however it was written.
    QByteArray WithoutBase64(QByteArray document);
}
