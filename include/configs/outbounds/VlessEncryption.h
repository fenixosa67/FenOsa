// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// VLESS Encryption, which protects the stream itself where there is no TLS. It is written as "none" or as
// mlkem768x25519plus.<native|xorpub|random>.<1rtt|0rtt>.<padding>.<keys>, with any number of paddings and keys.
namespace Configs {
    inline bool IsVlessEncrypted(const QString &encryption) { return !encryption.isEmpty() && encryption != QLatin1String("none"); }

    namespace Checks {
        // Xray looks at the paddings and keys only when it starts, and one that is wrong keeps all of its servers from starting.
        QString XrayVlessEncryption(const QString &encryption);
    }
}
