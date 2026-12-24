// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <string_view>

namespace Configs {
    class Server;
}

// What an entry of a document is called in the import report. A link itself is never shown: it holds the password.
namespace Subscription::Reading {
    enum class EntryKind { SingBoxOutbound, SingBoxEndpoint, XrayOutbound, XrayConfig, ClashProxy };

    // By its name, or by its number in the document when it has none.
    QString EntryLabel(EntryKind kind, const QString &name, int number);

    // "vless://example.com:443 #Name". The address comes from the server if the link could be read.
    QString LinkLabel(const QString &link, const Configs::Server *server = nullptr);

    // "OpenVPN config "Name"".
    QString FileLabel(const QString &kind, const QString &name);

    // Cut to a length that fits into a line of the report.
    QString ShortName(const QString &name);

    // The bytes as text without blanks at the ends.
    QString AsText(std::string_view bytes);
}
