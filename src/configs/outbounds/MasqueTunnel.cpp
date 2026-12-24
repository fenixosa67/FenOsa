// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/MasqueTunnel.h"

#include <QJsonDocument>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Tls.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    QStringList MasqueAddresses(const QStringList &items) {
        QStringList addresses;
        for (const auto &item : items) {
            auto address = item.trimmed();
            if (address.isEmpty()) continue;
            if (!address.contains(u'/')) address += address.contains(u':') ? "/128"_L1 : "/32"_L1;
            if (!ParseDiag::Active() || AcceptOptional(u"address"_s, Validation::Cidr(address), address)) addresses << address;
        }
        return addresses;
    }

    QJsonObject MasqueTls(const TLS &tls) {
        auto used = tls;
        used.enabled = true;
        // Only REALITY can go wrong in it.
        auto object = used.build().object;
        object.remove("reality"_L1);
        return object;
    }

    std::optional<QJsonObject> MasqueLinkHeaders(const QUrlQuery &query) {
        for (const auto &text : queryValueDecodings(query, u"headers"_s, true)) {
            const auto document = QJsonDocument::fromJson(text.toUtf8());
            if (document.isObject()) return document.object();
        }
        return {};
    }

    bool IsAuthorizationHeader(const QString &name) {
        return name.compare("authorization"_L1, Qt::CaseInsensitive) == 0;
    }

    namespace Checks {
        QString MasqueKey(const QString &key, Validation::Empty empty) {
            const auto text = key.trimmed();
            if (text.isEmpty()) return empty == Validation::Empty::Required ? Validation::Required(text) : QString();
            if (text.size() % 4 == 0 && Validation::Base64(text).isEmpty()) return {};
            return ValidationText::tr("Must be the base64 key from WARP registration (standard base64 with = padding).");
        }
    }
} // namespace Configs
