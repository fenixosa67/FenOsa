// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/Balancer.h"
#include "include/subscription/reading/Importers.h"

#include "include/base/Json.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/outbounds/custom.h"
#include "include/database/ProfilesRepo.h"
#include "include/subscription/reading/Labels.h"
#include "include/subscription/reading/XrayVless.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace Subscription::Reading {
namespace {
    // What Xray does with traffic by itself. Every config has some of these.
    bool isBuiltIn(const QJsonObject &outbound) {
        static const QSet<QString> protocols{"block", "blackhole", "direct", "dns", "freedom", "loopback"};
        return protocols.contains(outbound["protocol"].toString());
    }

    // Xray gave "proxySettings" up. Its tag moves to the setting that took over, unless that one is in use.
    QJsonArray withoutProxySettings(const QJsonArray &outbounds) {
        QJsonArray result;
        for (const auto &item : outbounds) {
            auto outbound = item.toObject();
            if (!outbound.contains("proxySettings")) {
                result.append(item);
                continue;
            }
            const auto tag = outbound.take("proxySettings").toObject()["tag"].toString();
            if (!tag.isEmpty() && Configs::XrayDialerProxyTags(outbound).isEmpty()) Configs::SetXrayDialerProxy(outbound, tag);
            result.append(outbound);
        }
        return result;
    }

    // Which outbounds connect through which others.
    class DialChains {
    public:
        explicit DialChains(const QJsonArray &outbounds) : outbounds(outbounds) {
            for (qsizetype i = 0; i < outbounds.size(); ++i) {
                const auto outbound = outbounds[i].toObject();
                const auto tag = outbound["tag"].toString();
                if (!tag.isEmpty() && !places.contains(tag)) places.insert(tag, i);
                auto tags = Configs::XrayDialerProxyTags(outbound);
                for (const auto &next : std::as_const(tags)) {
                    if (next != tag) links.insert(next);
                }
                dialed.append(std::move(tags));
            }
        }

        // Not a server for the user, but a step on the way to one.
        [[nodiscard]] bool isLink(const QString &tag) const { return !tag.isEmpty() && links.contains(tag); }

        // This outbound first, then all it needs.
        [[nodiscard]] QJsonArray from(qsizetype place) const {
            QJsonArray chain{outbounds[place]};
            QSet<QString> known{outbounds[place].toObject()["tag"].toString()};
            auto open = dialed[place];
            for (qsizetype i = 0; i < open.size(); ++i) {
                const auto tag = open[i];
                const auto next = places.constFind(tag);
                if (next == places.constEnd() || known.contains(tag)) continue;
                known.insert(tag);
                chain.append(outbounds[*next]);
                open += dialed[*next];
            }
            return chain;
        }

    private:
        const QJsonArray outbounds;
        QHash<QString, qsizetype> places;
        QList<QStringList> dialed;
        QSet<QString> links;
    };

    // Balancers and chains only work as a whole, so a complete config is run as it is.
    void importConfig(QJsonObject config, int number, Collector &collector) {
        if (!config.contains("outbounds")) return;
        if (config["outbounds"].isArray()) config["outbounds"] = withoutProxySettings(config["outbounds"].toArray());
        // FenOsa listens in place of the config's own client port. Other listeners could only collide with something.
        Configs::KeepXrayClientListener(config);
        RepairMissingFallback(config);
        const auto name = config.value("remarks").toString();
        auto server = CustomServer(Configs::Custom::CustomXrayFullConfig, QJsonObject2QString(config, false), name);
        collector.add({std::move(server)}, [&] { return EntryLabel(EntryKind::XrayConfig, name, number); });
    }

    // Either a server that can be edited or, where that would lose something, nothing, and the issues say what.
    Candidate asVless(const QJsonObject &outbound) {
        Candidate candidate;
        const auto flat = FlatVless(outbound, candidate.issues);
        if (flat.isEmpty()) return {};
        auto server = Configs::ProfilesRepo::NewProfile(QStringLiteral("xrayvless"));
        auto &vless = *server->XrayVLESS();
        // Unreadable, but Xray may understand it. Taken as it is, nothing of it is lost, so there is nothing to remark.
        if (!ReadNoting(candidate.issues, [&] { return vless.readSaved(flat); })) return {};

        const auto lost = LostKeysOf(outbound);
        const auto isFit = [&] {
            Validation::Issues problems;
            vless.check(problems);
            return !Validation::HasError(problems) && candidate.issues.isEmpty() && !WasRepaired(outbound, vless);
        };
        if (lost.isEmpty() || !isFit()) {
            for (const auto &key : lost) candidate.issues << AboutLostKey(key);
            candidate.server = std::move(server);
            return candidate;
        }
        QStringList paths;
        for (const auto &key : lost) paths << key.path;
        candidate.issues << WarningNote(QCoreApplication::translate("Validation", "Imported as a custom Xray outbound to keep %1, which a VLESS profile would drop.")
                                            .arg(paths.join(QLatin1String(", "))));
        return candidate;
    }

    void importOutbound(const QJsonObject &outbound, int number, Collector &collector) {
        if (outbound.isEmpty() || isBuiltIn(outbound)) return;
        const auto tag = outbound["tag"].toString();
        auto candidate = asVless(outbound);
        if (!candidate.server) {
            candidate.server = CustomServer(Configs::Custom::CustomXrayOutbound, QJsonObject2QString(outbound, false), tag);
        }
        collector.add(std::move(candidate), [&] { return EntryLabel(EntryKind::XrayOutbound, tag, number); });
    }

    void importOutbounds(const QJsonArray &written, Collector &collector) {
        const auto outbounds = withoutProxySettings(written);
        const DialChains chains(outbounds);
        for (qsizetype i = 0; i < outbounds.size(); ++i) {
            const auto outbound = outbounds[i].toObject();
            const auto tag = outbound["tag"].toString();
            const int number = static_cast<int>(i) + 1;
            if (outbound.isEmpty() || isBuiltIn(outbound) || chains.isLink(tag)) continue;
            const auto chain = chains.from(i);
            if (chain.size() == 1) {
                importOutbound(outbound, number, collector);
                continue;
            }
            // Without routing rules Xray uses the first outbound, which is the server itself.
            auto server = CustomServer(Configs::Custom::CustomXrayFullConfig, QJsonObject2QString(QJsonObject{{"outbounds", chain}}, false), tag);
            collector.add({std::move(server)}, [&] { return EntryLabel(EntryKind::XrayOutbound, tag, number); });
        }
    }
}

    void ImportXray(const QJsonDocument &json, JsonFormat format, Collector &collector) {
        switch (format) {
        case JsonFormat::XrayConfigs: {
            int number = 0;
            for (const auto &config : json.array()) importConfig(config.toObject(), ++number, collector);
            return;
        }
        case JsonFormat::XrayConfig:
            if (!json.object()["routing"].toObject()["balancers"].toArray().isEmpty()) return importConfig(json.object(), 1, collector);
            return importOutbounds(json.object()["outbounds"].toArray(), collector);
        case JsonFormat::XrayOutbounds: return importOutbounds(json.array(), collector);
        case JsonFormat::XrayOutbound: return importOutbound(json.object(), 1, collector);
        default: return;
        }
    }
}
