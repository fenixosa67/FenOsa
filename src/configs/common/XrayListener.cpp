// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayOutbound.h"

#include "include/configs/common/XrayObject.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        enum class ListenerKind { None, Socks, Other };

        ListenerKind listenerKind(const QJsonObject &inbound) {
            const auto protocol = XrayLower(inbound["protocol"_L1].toString());
            if (protocol == "socks"_L1 || protocol == "mixed"_L1) return ListenerKind::Socks;
            if (protocol == "http"_L1 || protocol == "tun"_L1) return ListenerKind::Other;
            // One that sends all to a fixed address, such as "api", does not carry the traffic of the device.
            const bool isDoor = protocol == "dokodemo-door"_L1 || protocol == "tunnel"_L1;
            return isDoor && inbound["settings"_L1]["followRedirect"_L1].toBool() ? ListenerKind::Other : ListenerKind::None;
        }

        bool isBlankJson(const QJsonValue &value) {
            return IsNothing(value) || value == QJsonValue(QString()) || value == QJsonValue(QJsonArray()) || value == QJsonValue(QJsonObject());
        }
    }

    // Other clients use the SOCKS port 10808. The rest may have rules of their own, such as "all of this port goes direct".
    int XrayClientListenerIndex(const QJsonArray &inbounds) {
        int firstSocks = -1, firstOther = -1;
        for (int i = 0; i < inbounds.size(); ++i) {
            const auto inbound = inbounds[i].toObject();
            const auto kind = listenerKind(inbound);
            if (kind == ListenerKind::Other && firstOther < 0) firstOther = i;
            if (kind != ListenerKind::Socks) continue;
            if (inbound["port"_L1].toVariant().toString().trimmed() == "10808"_L1) return i;
            if (firstSocks < 0) firstSocks = i;
        }
        return firstSocks >= 0 ? firstSocks : firstOther;
    }

    bool KeepXrayClientListener(QJsonObject &config) {
        const auto inbounds = config["inbounds"_L1].toArray();
        const auto kept = XrayClientListenerIndex(inbounds);
        bool isDropped = false;
        for (const auto &key : XrayKeys(config, u"inbounds"_s)) {
            const bool isOnlyListener = key == "inbounds"_L1 && inbounds.size() == 1 && kept >= 0;
            if (!isBlankJson(config.take(key)) && !isOnlyListener) isDropped = true;
        }
        if (kept >= 0) config.insert("inbounds"_L1, QJsonArray{inbounds[kept]});
        return isDropped;
    }

    void TakeOverXrayListener(QJsonObject &bridgeInbound, const QJsonObject &listener) {
        if (const auto tag = listener["tag"_L1].toString(); !tag.isEmpty()) bridgeInbound["tag"_L1] = tag;
        // One without it was most likely left out by mistake.
        if (listener.contains("sniffing"_L1)) bridgeInbound["sniffing"_L1] = listener["sniffing"_L1];
        const auto level = listener["settings"_L1]["userLevel"_L1];
        if (level.isUndefined()) return;
        auto settings = bridgeInbound["settings"_L1].toObject();
        settings["userLevel"_L1] = level;
        bridgeInbound["settings"_L1] = settings;
    }
}
