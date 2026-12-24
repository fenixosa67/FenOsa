// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayFinalmask.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/XrayObject.h"
#include "include/configs/common/XrayXdns.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList maskLayers{u"tcp"_s, u"udp"_s};
        const QStringList mkcpHeaders{u"dns"_s, u"dtls"_s, u"srtp"_s, u"utp"_s, u"wechat"_s, u"wireguard"_s};

        QJsonObject mkcpMask(const QJsonObject &settings) {
            QJsonObject mask{{u"type"_s, u"mkcp-legacy"_s}};
            if (!settings.isEmpty()) mask.insert(u"settings"_s, settings);
            return mask;
        }

        // Leaves one spelling of each key and the type in lower case.
        void tidyMask(QJsonObject &mask) {
            const auto type = XrayPlain(mask, u"type"_s);
            const auto settings = XrayPointer(mask, u"settings"_s);
            RemoveXrayKeys(mask, u"type"_s);
            RemoveXrayKeys(mask, u"settings"_s);
            if (!type.isUndefined()) mask.insert(u"type"_s, type.isString() ? QJsonValue(XrayLower(type.toString())) : type);
            if (!IsNothing(settings)) mask.insert(u"settings"_s, settings);
        }

        // Xray 26.5.29 made one type out of these.
        void upgradeMkcpMask(QJsonObject &mask) {
            const auto type = mask.value("type"_L1).toString();
            const auto settings = mask.value("settings"_L1).toObject();
            if (type == "mkcp-original"_L1) {
                mask = mkcpMask({});
            } else if (type == "mkcp-aes128gcm"_L1) {
                // An empty password has no form in the new type.
                if (const auto password = XrayPlain(settings, u"password"_s).toString(); !password.isEmpty()) mask = mkcpMask({{u"value"_s, password}});
            } else if (const auto header = type.startsWith("header-"_L1) ? type.mid(7) : QString(); mkcpHeaders.contains(header)) {
                QJsonObject renamed{{u"header"_s, header}};
                const auto domain = XrayPlain(settings, u"domain"_s).toString();
                if (header == "dns"_L1 && !domain.isEmpty()) renamed.insert(u"value"_s, domain);
                mask = mkcpMask(renamed);
            }
        }

        bool upgradeMask(QJsonObject &mask, bool isUdp) {
            const auto original = mask;
            tidyMask(mask);
            if (isUdp) {
                upgradeMkcpMask(mask);
                if (mask.value("type"_L1).toString() == "xdns"_L1) UpgradeXdnsSettings(mask);
            }
            return mask != original;
        }

        // Nothing for a header that Xray never had.
        std::optional<QString> mkcpHeader(const QString &written) {
            const auto name = XrayLower(written.trimmed());
            if (name.isEmpty() || name == "none"_L1) return QString();
            if (name == "wechat-video"_L1) return u"wechat"_s;
            if (name == "wechat"_L1 || !mkcpHeaders.contains(name)) return std::nullopt;
            return name;
        }
    }

    QString XrayMaskType(const QJsonObject &mask) {
        return XrayLower(XrayPlain(mask, u"type"_s).toString());
    }

    bool UpgradeXrayFinalmask(QJsonObject &finalmask) {
        bool isChanged = false;
        for (const auto &layer : maskLayers) {
            const auto keys = XrayKeys(finalmask, layer);
            if (!keys.isEmpty() && keys != QStringList{layer}) {
                const auto value = XrayPointer(finalmask, layer);
                RemoveXrayKeys(finalmask, layer);
                if (!value.isNull()) finalmask.insert(layer, value);
                isChanged = true;
            }
            const bool isUdp = layer == "udp"_L1;
            isChanged |= EditXrayItems(finalmask, layer, [isUdp](QJsonObject &mask, const QString &) { return upgradeMask(mask, isUdp); });
        }
        return isChanged;
    }

    void AddXrayKcpMasks(QJsonObject &finalmask, const QString &field, const QString &header, const QString &domain, const QString &seed) {
        const auto known = mkcpHeader(header);
        if (!known) {
            ParseDiag::Warn(field, ValidationText::tr("Xray does not know the mKCP header type \"%1\", so it was ignored.").arg(header.trimmed()), header);
        }
        const auto name = known.value_or(QString());
        if (name.isEmpty() && seed.isEmpty()) return;

        // The mask of xdns has to stay the last one.
        auto masks = finalmask.value("udp"_L1).toArray();
        auto place = masks.size();
        for (qsizetype i = masks.size() - 1; i >= 0; --i) {
            const auto type = XrayMaskType(masks.at(i).toObject());
            if (type == "mkcp-legacy"_L1) return;
            if (type == "xdns"_L1) place = i;
        }
        // Inside the header, the old mKCP encrypted with the seed, or scrambled when it had none.
        if (!name.isEmpty()) {
            QJsonObject settings{{u"header"_s, name}};
            if (name == "dns"_L1 && !domain.isEmpty()) settings.insert(u"value"_s, domain);
            masks.insert(place, mkcpMask(settings));
        }
        masks.insert(place, mkcpMask(seed.isEmpty() ? QJsonObject() : QJsonObject{{u"value"_s, seed}}));
        finalmask.insert("udp"_L1, masks);
    }

    QJsonObject SharedXrayFinalmask(const QJsonObject &finalmask) {
        auto shared = finalmask;
        for (const auto &layer : maskLayers) {
            for (const auto &key : XrayKeys(shared, layer)) {
                if (!shared.value(key).isArray()) continue;
                auto masks = shared.value(key).toArray();
                for (auto i = masks.size() - 1; i >= 0; --i) {
                    // It looks at the sources of a listener.
                    if (XrayMaskType(masks.at(i).toObject()) == "filter"_L1) masks.removeAt(i);
                }
                if (masks.isEmpty()) shared.remove(key);
                else shared.insert(key, masks);
            }
        }
        return shared;
    }
}
