// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayOutbound.h"

#include <cmath>

#include "include/configs/common/XrayFinalmask.h"
#include "include/configs/common/XrayObject.h"
#include "include/configs/common/xrayMultiplex.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Xray had one list of servers, each with a list of users, and used the first of both. An address beside the list outranked it.
        bool flattenXrayServers(QJsonObject &settings, const QString &list, bool hasUsers) {
            if (XrayKeys(settings, list).isEmpty()) return false;
            auto server = XrayPointer(settings, list).toArray().at(0).toObject();
            const bool isFlat = !IsNothing(XrayPointer(settings, u"address"_s));
            if (!isFlat && server.isEmpty()) return false;
            RemoveXrayKeys(settings, list);
            if (isFlat) return true;

            const auto moveUp = [&settings](const QJsonObject &from) {
                for (auto it = from.begin(); it != from.end(); ++it) {
                    // Xray never took it from such a list, and beside the settings it would open this computer to the server.
                    if (it.key().compare("reverse"_L1, Qt::CaseInsensitive) == 0) continue;
                    RemoveXrayKeys(settings, it.key());
                    settings.insert(it.key(), it.value());
                }
            };
            if (hasUsers) {
                moveUp(XrayPointer(server, u"users"_s).toArray().at(0).toObject());
                RemoveXrayKeys(server, u"users"_s);
            }
            moveUp(server);
            return true;
        }

        bool moveXrayMuxIntoSettings(QJsonObject &outbound, QJsonObject &settings) {
            const auto mux = XrayPointer(outbound, u"mux"_s).toObject();
            if (!RemoveXrayKeys(outbound, u"mux"_s)) return false;
            const bool isWanted = XrayPointer(settings, u"multiplex"_s).isUndefined() && XrayPlain(mux, u"enabled"_s).toBool();
            if (!isWanted) return true;
            const auto number = [&mux](const QString &key) { return XrayPlain(mux, key).toInt(); };
            const XrayMuxSettings old{number(u"concurrency"_s), number(u"maxConnections"_s), number(u"xudpConcurrency"_s),
                                      XrayPlain(mux, u"xudpProxyUDP443"_s).toString()};
            if (const auto multiplex = old.Build(); !multiplex.isEmpty()) settings.insert(u"multiplex"_s, multiplex);
            return true;
        }

        // False when the masks there cannot be read.
        bool addProxyProtocolMask(QJsonObject &outbound, int version) {
            bool isPossible = false;
            const auto add = [&](XrayObject &finalmask) {
                const auto tcp = finalmask.pointer(u"tcp"_s);
                isPossible = IsNothing(tcp) || tcp.isArray();
                if (!isPossible) return;
                auto masks = tcp.toArray();
                for (const auto &mask : masks) {
                    if (XrayMaskType(mask.toObject()) == "proxy-protocol"_L1) return;
                }
                masks.append(QJsonObject{{u"type"_s, u"proxy-protocol"_s}, {u"settings"_s, QJsonObject{{u"version"_s, version}}}});
                finalmask.set(u"tcp"_s, masks);
            };
            auto edited = outbound;
            XrayObject(edited).inside(u"streamSettings"_s, [&](XrayObject &stream) { stream.inside(u"finalmask"_s, add, true); }, true);
            if (isPossible) outbound = edited;
            return isPossible;
        }

        bool replaceProxyProtocol(QJsonObject &outbound, QJsonObject &settings) {
            const auto value = XrayPlain(settings, u"proxyProtocol"_s);
            const double version = value.toDouble(-1);
            // Xray cannot read anything else, which must not be hidden here.
            const bool isNumber = value.isDouble() && version >= 0 && version <= 4294967295.0 && version == std::floor(version);
            if (!isNumber) return false;
            if ((version == 1 || version == 2) && !addProxyProtocolMask(outbound, static_cast<int>(version))) return false;
            RemoveXrayKeys(settings, u"proxyProtocol"_s);
            return true;
        }

        // finalRules is the old name of firewall, which outranks it even when it is empty; blockDelay is the old name of delay and
        // outranks that.
        bool renameFirewallKeys(QJsonObject &settings) {
            const auto rules = XrayPointer(settings, u"finalRules"_s);
            const bool hadRules = RemoveXrayKeys(settings, u"finalRules"_s);
            if (!IsNothing(rules) && IsNothing(XrayPointer(settings, u"firewall"_s))) {
                RemoveXrayKeys(settings, u"firewall"_s);
                settings.insert(u"firewall"_s, rules);
            }
            const bool hadDelays = EditXrayItems(settings, u"firewall"_s, [](QJsonObject &rule, const QString &) {
                const auto delay = XrayPointer(rule, u"blockDelay"_s);
                if (!RemoveXrayKeys(rule, u"blockDelay"_s)) return false;
                if (!delay.isNull()) {
                    RemoveXrayKeys(rule, u"delay"_s);
                    rule.insert(u"delay"_s, delay);
                }
                return true;
            });
            return hadRules || hadDelays;
        }

        QString xrayProtocol(const QJsonObject &outbound) {
            return XrayLower(XrayPlain(outbound, u"protocol"_s).toString());
        }

        bool isXrayBlackhole(const QString &protocol) {
            return protocol == "blackhole"_L1 || protocol == "block"_L1;
        }

        // What Xray itself makes of a blackhole.
        bool replaceBlackhole(QJsonObject &outbound) {
            const auto isUsual = [](const QJsonValue &value) { return IsNothing(value) || value.isObject(); };
            const auto settings = XrayPointer(outbound, u"settings"_s);
            const auto response = XrayPointer(settings.toObject(), u"response"_s);
            if (!isUsual(settings) || !isUsual(response)) return false;
            QJsonObject rule{{u"action"_s, u"block"_s}, {u"delay"_s, 0}, {u"logLevel"_s, u"none"_s}};
            if (response.isObject()) rule.insert(u"reply"_s, response);
            for (const auto &key : {u"protocol"_s, u"settings"_s, u"streamSettings"_s, u"proxySettings"_s}) RemoveXrayKeys(outbound, key);
            outbound.insert(u"protocol"_s, u"freedom"_s);
            outbound.insert(u"settings"_s, QJsonObject{{u"firewall"_s, QJsonArray{rule}}});
            return true;
        }
    }

    bool UpgradeXrayOutbound(QJsonObject &outbound) {
        const auto protocol = xrayProtocol(outbound);
        QString settingsKey;
        const auto held = XrayObject(outbound).pointer(u"settings"_s, &settingsKey);
        // Xray would turn a blackhole into Freedom without the outbound that a chain puts before it, and so let traffic out.
        if (isXrayBlackhole(protocol) || !held.isObject()) return false;
        auto settings = held.toObject();
        bool isChanged = false;
        if (protocol == "vless"_L1 || protocol == "vmess"_L1) {
            isChanged = flattenXrayServers(settings, u"vnext"_s, true);
            isChanged |= moveXrayMuxIntoSettings(outbound, settings);
        } else if (protocol == "trojan"_L1 || protocol == "shadowsocks"_L1) {
            isChanged = flattenXrayServers(settings, u"servers"_s, false);
        } else if (protocol == "socks"_L1 || protocol == "http"_L1) {
            isChanged = flattenXrayServers(settings, u"servers"_s, true);
        } else if (protocol == "freedom"_L1 || protocol == "direct"_L1) {
            isChanged = renameFirewallKeys(settings);
            isChanged |= replaceProxyProtocol(outbound, settings);
        }
        if (isChanged) outbound.insert(settingsKey, settings);
        return isChanged;
    }

    bool UpgradeXrayConfig(QJsonObject &config) {
        return EditXrayItems(config, u"outbounds"_s, [](QJsonObject &outbound, const QString &) {
            // The outbounds of a whole configuration get nothing put before them, so a blackhole may become Freedom here.
            return isXrayBlackhole(xrayProtocol(outbound)) ? replaceBlackhole(outbound) : UpgradeXrayOutbound(outbound);
        });
    }
}
