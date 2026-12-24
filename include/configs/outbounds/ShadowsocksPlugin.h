// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <optional>

namespace clash {
    struct Entry;
}

// The plugins of Shadowsocks, which disguise its connections. The core has two of them built in.
namespace Configs {
    struct ShadowsocksPlugin {
        // Empty for none.
        QString name;
        // As the plugin itself takes them: "key=value;key", with a backslash before a sign that is meant literally.
        QString options;

        // From "name;options".
        static ShadowsocksPlugin FromText(const QString &text);
        // Nothing when the server cannot be used without what the core's plugins lack.
        static std::optional<ShadowsocksPlugin> FromClash(const clash::Entry &entry);
    };

    // ShadowTLS is no plugin here but a server of its own in a chain: how to set that up.
    QString ShadowTlsInstead();

    namespace Checks {
        QString ShadowsocksPluginName(const QString &name);
        QString ShadowsocksPluginOptions(const ShadowsocksPlugin &plugin);
    }
}
