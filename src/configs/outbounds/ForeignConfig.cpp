// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/ForeignConfig.h"

#include <QCoreApplication>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>

#include <algorithm>

#include "include/configs/common/XrayObject.h"
#include "include/configs/common/XrayOutbound.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        bool saysNothing(const QJsonValue &value) {
            return IsNothing(value) || value == QJsonValue(QString()) || value == QJsonValue(QJsonArray()) || value == QJsonValue(QJsonObject());
        }

        // Xray takes "none" for no file.
        bool namesNoFile(const QJsonValue &value) {
            return saysNothing(value) || value == "none"_L1;
        }

        // Both cores read keys in any case.
        template <typename Holds>
        bool allSpellings(const QJsonObject &object, const QString &name, Holds holds) {
            return std::ranges::all_of(XrayKeys(object, name), [&](const QString &key) { return holds(object.value(key)); });
        }

        bool isSshServerOff(const QJsonValue &value) {
            return !value.toBool() && allSpellings(value.toObject(), u"enabled"_s, [](const QJsonValue &enabled) { return !enabled.toBool(); });
        }

        // The core only builds it when it is to listen.
        bool isV2RayApiOff(const QJsonValue &value) {
            return allSpellings(value.toObject(), u"listen"_s, &saysNothing);
        }

        struct Unwanted {
            // Where it stands: "log.output". "rules[]" is each object of a list.
            const char *path;
            // %1 is the object around it.
            const char *message;
            // The remark repeats what was there.
            bool isShown = false;
            bool (*isHarmless)(const QJsonValue &) = &saysNothing;
        };

        constexpr auto kOpensPort = QT_TRANSLATE_NOOP("Validation", "Removed from the imported configuration: it would open a port on this computer that other devices could reach.");
        constexpr auto kWritesFile = QT_TRANSLATE_NOOP("Validation", "Removed from the imported configuration: it would write a file on this computer at a path the sender chose.");
        constexpr auto kReverseProxy = QT_TRANSLATE_NOOP("Validation", "Removed the reverse proxy from the imported configuration: it would let the server reach this computer and its network.");
        constexpr auto kWrapper = QT_TRANSLATE_NOOP("Validation", "Removed the %1 wrapper path from the imported configuration; add it back only if you trust that program.");

        // Works on every object at the end of the path.
        bool editAlong(QJsonObject &from, const QString &path, const QString &at, const XrayEdit &edit) {
            if (path.isEmpty()) return edit(from, at);
            const auto name = path.section(u'.', 0, 0), rest = path.section(u'.', 1);
            const auto deeper = [&](QJsonObject &inner, const QString &innerAt) { return editAlong(inner, rest, innerAt, edit); };
            return name.endsWith("[]"_L1) ? EditXrayItems(from, name.chopped(2), deeper, at) : EditXrayObjects(from, name, deeper, at);
        }

        bool removeUnwanted(QJsonObject &from, const Unwanted &what, const QString &at, Validation::Issues &into) {
            const auto path = QString::fromLatin1(what.path);
            const auto dot = path.lastIndexOf(u'.');
            return editAlong(from, path.left(std::max<qsizetype>(dot, 0)), at, [&](QJsonObject &around, const QString &aroundAt) {
                bool isChanged = false;
                for (const auto &key : XrayKeys(around, path.sliced(dot + 1))) {
                    const auto value = around.value(key);
                    if (what.isHarmless(value)) continue;
                    const auto message = ValidationText::tr(what.message).replace("%1"_L1, aroundAt.section(u'.', -2, -2).toUpper());
                    into.append({Validation::Severity::Warning, aroundAt + key, message, what.isShown ? value.toString() : QString()});
                    around.remove(key);
                    isChanged = true;
                }
                return isChanged;
            });
        }

        bool removeAllOf(QJsonObject &from, const QList<Unwanted> &list, const QString &at, Validation::Issues &into) {
            bool isChanged = false;
            for (const auto &what : list) isChanged |= removeUnwanted(from, what, at, into);
            return isChanged;
        }

        // They reach Tor as they are, so a name can bring a second command with it.
        bool isTorOption(const QString &name) {
            const auto isPlain = [](QChar c) { return c == u'_' || (c.unicode() < 128 && c.isLetterOrNumber()); };
            return !name.isEmpty() && std::ranges::all_of(name, isPlain);
        }

        // ClientTransportPlugin and ServerTransportPlugin name a program to start. Tor also knows them by their first letters.
        bool startsTorPlugin(const QString &option) {
            const auto isShortFor = [&option](QLatin1StringView name) { return name.startsWith(option, Qt::CaseInsensitive); };
            return option.size() >= 4 && (isShortFor("ClientTransportPlugin"_L1) || isShortFor("ServerTransportPlugin"_L1));
        }

        bool cleanTorOptions(QJsonObject &options, const QString &at, Validation::Issues &into) {
            bool isChanged = false;
            for (const auto &name : options.keys()) {
                if (isTorOption(name) && !startsTorPlugin(name)) continue;
                if (isTorOption(name)) {
                    const auto message = ValidationText::tr("Removed the Tor option %1 from the imported configuration: it makes Tor start a program on this computer.");
                    into.append({Validation::Severity::Warning, at + name, message.arg(name), options.value(name).toString()});
                } else {
                    into.append({Validation::Severity::Warning, at.chopped(1), ValidationText::tr("Removed a Tor option with an invalid name from the imported configuration: option names use only letters, digits and underscores, like UseBridges."), name});
                }
                options.remove(name);
                isChanged = true;
            }
            return isChanged;
        }

        // Of the listeners only those that serve this computer.
        bool isLocalInbound(const QJsonObject &inbound) {
            if (XrayKeys(inbound, u"type"_s).isEmpty()) return false;
            if (allSpellings(inbound, u"type"_s, [](const QJsonValue &type) { return type == "tun"_L1; })) return true;
            static const QStringList localTypes{u"mixed"_s, u"socks"_s, u"http"_s, u"direct"_s, u"redirect"_s, u"tproxy"_s};
            const auto isLocalAddress = [](const QJsonValue &address) {
                // Without one the core listens on 127.0.0.1.
                return saysNothing(address) || QHostAddress(address.toString()).isLoopback();
            };
            return allSpellings(inbound, u"type"_s, [](const QJsonValue &type) { return localTypes.contains(type.toString()); }) &&
                   allSpellings(inbound, u"listen"_s, isLocalAddress) &&
                   // To get a certificate, it may answer on the public ports.
                   allSpellings(inbound, u"tls"_s, &saysNothing);
        }

        bool dropOpenInbounds(QJsonObject &config, Validation::Issues &into) {
            bool isChanged = false;
            for (const auto &key : XrayKeys(config, u"inbounds"_s)) {
                const auto inbounds = config.value(key).toArray();
                QJsonArray local;
                for (qsizetype i = 0; i < inbounds.size(); ++i) {
                    const auto inbound = inbounds.at(i).toObject();
                    if (isLocalInbound(inbound)) {
                        local.append(inbound);
                        continue;
                    }
                    into.append({Validation::Severity::Warning, u"%1[%2]"_s.arg(key).arg(i),
                                 ValidationText::tr("Removed this inbound from the imported configuration: it could let other devices connect through this computer. Only tun inbounds and local proxies that listen on 127.0.0.1 or ::1 are kept."),
                                 inbound.value(XrayKeys(inbound, u"type"_s).value(0)).toString()});
                }
                if (local.size() == inbounds.size()) continue;
                config.insert(key, local);
                isChanged = true;
            }
            return isChanged;
        }
    }

    bool CleanSingBoxOutbound(QJsonObject &outbound, const QString &at, Validation::Issues &into) {
        static const QHash<QString, QList<Unwanted>> byType{
            {u"tor"_s, {
                {"executable_path", QT_TRANSLATE_NOOP("Validation", "Removed the Tor executable path from the imported configuration; add it back only if you trust that program."), true},
                {"extra_args", QT_TRANSLATE_NOOP("Validation", "Removed the Tor command-line arguments from the imported configuration: they can make Tor start other programs.")},
                {"data_directory", QT_TRANSLATE_NOOP("Validation", "Removed the Tor data directory from the imported configuration: Tor reads its torrc file from there, which can make it start other programs."), true},
            }},
            {u"openconnect"_s, {
                {"csd.wrapper_path", kWrapper, true},
                {"hip.wrapper_path", kWrapper, true},
                {"tncc.wrapper_path", kWrapper, true},
            }},
            {u"tailscale"_s, {
                {"ssh_server", QT_TRANSLATE_NOOP("Validation", "Removed the Tailscale SSH server from the imported configuration: it would let devices on that tailnet open a shell on this computer."), false, &isSshServerOff},
                {"taildrop_directory", QT_TRANSLATE_NOOP("Validation", "Removed the Taildrop folder from the imported configuration: devices on that tailnet could place files there. Received files now go to the default folder."), true},
                {"state_directory", QT_TRANSLATE_NOOP("Validation", "Removed the Tailscale state folder from the imported configuration: it could reuse the Tailscale device of another profile. The default state folder is used instead."), true},
            }},
        };
        bool isChanged = false;
        for (const auto &key : XrayKeys(outbound, u"type"_s)) {
            const auto type = outbound.value(key).toString();
            isChanged |= removeAllOf(outbound, byType.value(type), at, into);
            if (type != "tor"_L1) continue;
            const auto clean = [&into](QJsonObject &options, const QString &path) { return cleanTorOptions(options, path, into); };
            isChanged |= EditXrayObjects(outbound, u"torrc"_s, clean, at);
        }
        return isChanged;
    }

    bool CleanSingBoxConfig(QJsonObject &config, Validation::Issues &into) {
        static const QList<Unwanted> unwanted{
            {"services", kOpensPort},
            {"certificate_providers", kOpensPort},
            {"log.output", kWritesFile, true},
            {"experimental.clash_api", QT_TRANSLATE_NOOP("Validation", "Removed the Clash API from the imported configuration: web pages and programs on this computer could use it to control the core, and its external_ui setting downloads files.")},
            {"experimental.v2ray_api", QT_TRANSLATE_NOOP("Validation", "Removed the V2Ray API from the imported configuration: FenOsa's core is built without it and would not start, and it would open a statistics port on this computer."), false, &isV2RayApiOff},
            {"experimental.debug.listen", kOpensPort, true},
            {"experimental.cache_file.path", kWritesFile, true},
            {"network_namespaces[].pid_file", kWritesFile, true},
        };
        bool isChanged = dropOpenInbounds(config, into);
        isChanged |= removeAllOf(config, unwanted, {}, into);
        for (const auto &list : {u"outbounds"_s, u"endpoints"_s}) {
            isChanged |= EditXrayItems(config, list, [&into](QJsonObject &item, const QString &at) { return CleanSingBoxOutbound(item, at, into); });
        }
        return isChanged;
    }

    bool CleanXrayOutbound(QJsonObject &outbound, const QString &at, Validation::Issues &into) {
        const auto inStream = [&into](QJsonObject &stream, const QString &path) { return StripXrayStreamKeyLog(stream, path, into); };
        const bool hadReverse = removeUnwanted(outbound, {"settings.reverse", kReverseProxy}, at, into);
        return EditXrayObjects(outbound, u"streamSettings"_s, inStream, at) || hadReverse;
    }

    bool CleanXrayConfig(QJsonObject &config, Validation::Issues &into) {
        static const QList<Unwanted> unwanted{
            {"api", kOpensPort},
            {"metrics", kOpensPort},
            {"reverse", kReverseProxy},
            // Xray sets them for the whole process, which is FenOsa's core.
            {"env", QT_TRANSLATE_NOOP("Validation", "Removed the environment variables from the imported configuration: they would apply to FenOsa's core and to the programs it starts.")},
            {"geodata", QT_TRANSLATE_NOOP("Validation", "Removed the geodata updater from the imported configuration: it would download files from addresses the sender chose and replace files in FenOsa's folder.")},
            {"routing.rules[].webhook", QT_TRANSLATE_NOOP("Validation", "Removed the webhook from this routing rule: it would send the details of every matching connection to an address the sender chose.")},
            {"log.access", kWritesFile, true, &namesNoFile},
            {"log.error", kWritesFile, true, &namesNoFile},
        };
        // The one that clients use stays. It never opens, but rules may ask for it.
        bool isChanged = KeepXrayClientListener(config);
        if (isChanged) {
            into.append({Validation::Severity::Warning, u"inbounds"_s,
                         ValidationText::tr("Removed the inbounds from the imported configuration: FenOsa adds its own local inbound, and these could let other devices connect through this computer."), {}});
        }
        isChanged |= removeAllOf(config, unwanted, {}, into);
        isChanged |= EditXrayItems(config, u"outbounds"_s, [&into](QJsonObject &outbound, const QString &at) { return CleanXrayOutbound(outbound, at, into); });
        return isChanged;
    }

    bool StripXrayStreamKeyLog(QJsonObject &stream, const QString &at, Validation::Issues &into) {
        static const QList<Unwanted> unwanted{
            {"tlsSettings.masterKeyLog", kWritesFile, true, &namesNoFile},
            {"realitySettings.masterKeyLog", kWritesFile, true, &namesNoFile},
        };
        bool isChanged = removeAllOf(stream, unwanted, at, into);
        // The leg of XHTTP for downloads is a stream as well.
        for (const auto &leg : {u"xhttpSettings.downloadSettings"_s, u"xhttpSettings.extra.downloadSettings"_s,
                                u"splithttpSettings.downloadSettings"_s, u"splithttpSettings.extra.downloadSettings"_s}) {
            isChanged |= editAlong(stream, leg, at, [&into](QJsonObject &inner, const QString &path) { return StripXrayStreamKeyLog(inner, path, into); });
        }
        const auto clean = [&into](QJsonObject &masks, const QString &path) { return StripXrayFinalmaskKeyLog(masks, path, into); };
        return EditXrayObjects(stream, u"finalmask"_s, clean, at) || isChanged;
    }

    // XDNS asks its resolvers over TLS.
    bool StripXrayFinalmaskKeyLog(QJsonObject &finalmask, const QString &at, Validation::Issues &into) {
        return removeUnwanted(finalmask, {"udp[].settings.resolvers[].tlsConfig.masterKeyLog", kWritesFile, true, &namesNoFile}, at, into);
    }
}
