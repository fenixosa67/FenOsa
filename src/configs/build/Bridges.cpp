// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Bridges.h"

#include <QHash>

#include "include/configs/build/Tags.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    QJsonObject BridgeEndpoint::singInbound(const QString &tag) const {
        const QJsonObject user{{"username"_L1, password}, {"password"_L1, password}};
        return {{"type"_L1, u"socks"_s},
                {"tag"_L1, tag},
                {"listen"_L1, host},
                {"listen_port"_L1, port},
                {"users"_L1, QJsonArray{user}}};
    }

    QJsonObject BridgeEndpoint::singOutbound() const {
        return {{"type"_L1, u"socks"_s},
                {"server"_L1, host},
                {"server_port"_L1, port},
                {"username"_L1, password},
                {"password"_L1, password}};
    }

    QJsonObject BridgeEndpoint::xrayInbound(const QString &tag) const {
        const QJsonObject account{{"user"_L1, password}, {"pass"_L1, password}};
        return {{"protocol"_L1, u"socks"_s},
                {"tag"_L1, tag},
                {"listen"_L1, host},
                {"port"_L1, port},
                {"settings"_L1, QJsonObject{{"auth"_L1, u"password"_s}, {"udp"_L1, true}, {"accounts"_L1, QJsonArray{account}}}}};
    }

    QJsonObject BridgeEndpoint::xrayOutbound(const QString &tag) const {
        return {{"protocol"_L1, u"socks"_s},
                {"tag"_L1, tag},
                {"settings"_L1, QJsonObject{{"address"_L1, host}, {"port"_L1, port}, {"user"_L1, password}, {"pass"_L1, password}}}};
    }

    namespace {
        // Goes through the bridges that lead back to sing-box. Several may share a target, when the
        // servers of a selector are all reached through the same one; the later ones get a number.
        template <typename Use>
        void forEachIntoSing(const QList<Bridge> &bridges, BridgeNames names, const Use &use) {
            QHash<QString, int> seen;
            for (const auto &bridge: bridges) {
                if (bridge.kind != Bridge::Kind::XrayToSing) continue;
                if (names == BridgeNames::ByPort) {
                    use(bridge, Tag::hop(Tag::Bridge, bridge.endpoint.port));
                    continue;
                }
                const auto tag = Tag::Bridge + u'-' + bridge.target;
                const int repeat = seen[bridge.target]++;
                use(bridge, repeat == 0 ? tag : Tag::hop(tag, repeat));
            }
        }

        QString xrayListenerTag(const Bridge &bridge) { return bridge.target + "-inbound"_L1; }
    } // namespace

    QJsonArray BridgeSet::singInbounds(BridgeNames names) const {
        QJsonArray inbounds;
        forEachIntoSing(all_, names, [&](const Bridge &bridge, const QString &tag) { inbounds.append(bridge.endpoint.singInbound(tag)); });
        return inbounds;
    }

    QJsonArray BridgeSet::singRules(BridgeNames names) const {
        QJsonArray rules;
        forEachIntoSing(all_, names, [&](const Bridge &bridge, const QString &tag) {
            rules.append(QJsonObject{{"inbound"_L1, tag}, {"action"_L1, u"route"_s}, {"outbound"_L1, bridge.target}});
        });
        return rules;
    }

    QJsonArray BridgeSet::xrayInbounds() const {
        QJsonArray inbounds;
        for (const auto &bridge: all_) {
            if (bridge.kind == Bridge::Kind::SingToXray) inbounds.append(bridge.endpoint.xrayInbound(xrayListenerTag(bridge)));
        }
        return inbounds;
    }

    QJsonArray BridgeSet::xrayRules() const {
        QJsonArray rules;
        for (const auto &bridge: all_) {
            if (bridge.kind != Bridge::Kind::SingToXray) continue;
            rules.append(QJsonObject{{"type"_L1, u"field"_s},
                                     {"inboundTag"_L1, QJsonArray{xrayListenerTag(bridge)}},
                                     {"outboundTag"_L1, bridge.target}});
        }
        return rules;
    }
} // namespace Configs::Building
