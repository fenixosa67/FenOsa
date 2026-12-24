// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Importers.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Reader.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/common/utils.h"
#include "include/database/ProfilesRepo.h"
#include "include/subscription/reading/Labels.h"
#include "include/subscription/reading/YamlMerge.h"

#include <QByteArrayView>
#include <QCoreApplication>
#include <QSet>
#include <QUrl>

#include <functional>
#include <optional>

namespace Subscription::Reading {
namespace {
    // The YAML library takes a zero byte near the beginning for a sign of UTF-16 and then reads past the end.
    // So damaged text is cleaned first; sound text is read in place.
    fkyaml::node yamlOf(std::string_view text) {
        const bool isSound = QByteArrayView(text.data(), static_cast<qsizetype>(text.size())).isValidUtf8()
                             && !text.starts_with("\xEF\xBB\xBF") && text.find('\0') == std::string_view::npos;
        if (isSound) return fkyaml::node::deserialize(text.data(), text.data() + text.size());
        auto clean = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
        clean.remove(QChar(QChar::Null));
        if (clean.startsWith(QChar(QChar::ByteOrderMark))) clean.remove(0, 1);
        const auto utf8 = clean.toStdString();
        return fkyaml::node::deserialize(utf8.data(), utf8.data() + utf8.size());
    }

    // What went wrong, if anything; empty if that is unknown. A hostile document can make the library throw nearly anything.
    std::optional<QString> failureIn(const std::function<void()> &work) {
        try {
            work();
            return std::nullopt;
        } catch (const std::exception &problem) {
            return QString::fromUtf8(problem.what());
        } catch (...) {
            return QString();
        }
    }

    // Groups and built-in ways out, which stand among the servers in some configs.
    bool isBuiltInClashType(const QString &type) {
        static const QSet<QString> types{"compatible", "direct", "dns", "fallback", "load-balance", "pass",
                                         "reject", "reject-drop", "relay", "select", "url-test"};
        return types.contains(type.toLower());
    }

    // sing-box covers a part of VLESS; the rest needs Xray.
    bool needsXray(const clash::Proxies &proxy) {
        if (proxy.type != "vless") return false;
        static const QSet<QString> commonFlows{QString(), "none", "xtls-rprx-vision"};
        const bool isEncrypted = !proxy.encryption.empty() && proxy.encryption != "none";
        const bool checksName = !QString::fromStdString(proxy.name_cert_verify).trimmed().isEmpty();
        // sing-box would escape the '/' at the beginning.
        const bool hasServicePath = proxy.network == "grpc" && proxy.grpc_opts.grpc_service_name.starts_with('/');
        Configs::VlessTraits traits;
        traits.transport = proxy.network == "tcp" ? QStringLiteral("raw") : QString::fromStdString(proxy.network);
        traits.reality = proxy.tls && !proxy.reality_opts.public_key.empty();
        traits.xrayOnly = isEncrypted || checksName || hasServicePath || !commonFlows.contains(QString::fromStdString(proxy.flow).trimmed().toLower());
        return Configs::useXrayVless(traits);
    }

    struct ProxyFacts {
        QString name;
        QString type;
        // Null when FenOsa has no such type.
        Server server;
        bool isReadable = false;
    };

    // The object of the YAML reader takes several kilobytes, so it lives only here, one at a time.
    ProxyFacts readProxy(const fkyaml::node &entry) {
        const auto proxy = clash::ReadEntry(entry);
        ProxyFacts facts{.name = QString::fromStdString(proxy.name), .type = QString::fromStdString(proxy.type)};
        const auto *protocol = Configs::Protocols::ForClash(proxy.type);
        if (protocol == nullptr) return facts;
        facts.server = Configs::ProfilesRepo::NewProfile(needsXray(proxy) ? QStringLiteral("xrayvless") : QString(protocol->Id()));
        facts.isReadable = facts.server->outbound->readClash(proxy);
        if (const auto dialer = QString::fromStdString(proxy.dialer_proxy).trimmed(); !dialer.isEmpty()) {
            Configs::ParseDiag::Warn(QStringLiteral("dialer-proxy"), QCoreApplication::translate("Validation", "This profile connects to the server directly, not through \"%1\".").arg(dialer));
        }
        return facts;
    }

    void importProxy(const fkyaml::node &entry, int number, Collector &collector) {
        ProxyFacts facts;
        Validation::Issues issues;
        ReadNoting(issues, [&] {
            facts = readProxy(entry);
            return facts.isReadable;
        });
        const Label label = [&] { return EntryLabel(EntryKind::ClashProxy, facts.name, number); };
        if (facts.server) {
            collector.add({std::move(facts.server), facts.isReadable, std::move(issues)}, label);
        } else if (!isBuiltInClashType(facts.type)) {
            issues << WarningNote(facts.type.isEmpty() ? QCoreApplication::translate("Validation", "Missing \"type\".")
                                                       : QCoreApplication::translate("Validation", "Unsupported Clash type \"%1\".").arg(facts.type));
            collector.refuse(label, std::move(issues));
        }
    }

    // Only for a report, so it is no matter if even the name cannot be read.
    QString nameOfEntry(const fkyaml::node &entry) {
        QString name;
        failureIn([&] { name = QString::fromStdString(clash::ReadEntryName(entry)); });
        return name;
    }

    void importEntryOf(const fkyaml::node &entry, int number, YamlMerge &merge, Collector &collector) {
        std::optional<fkyaml::node> resolved;
        const auto failure = failureIn([&] {
            resolved = merge.resolved(entry);
            importProxy(resolved ? *resolved : entry, number, collector);
        });
        if (!failure) return;
        const auto reason = failure->isEmpty() ? QCoreApplication::translate("Validation", "Could not be read.")
                                               : QCoreApplication::translate("Validation", "Could not be read: %1").arg(*failure);
        collector.refuse([&] { return EntryLabel(EntryKind::ClashProxy, nameOfEntry(resolved ? *resolved : entry), number); }, {ErrorNote(reason)});
    }

    // Lists that the config would download by itself.
    struct Providers {
        Validation::Issues issues;
        QList<LinkedSubscription> subscriptions;
    };

    Providers providersOf(const fkyaml::node &section) {
        Providers found;
        for (const auto &provider : clash::ReadProviders(section)) {
            const auto name = QString::fromStdString(provider.name);
            const auto url = QString::fromStdString(provider.url).trimmed();
            const auto scheme = QUrl(url).scheme().toLower();
            if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) {
                found.issues << WarningNote(QCoreApplication::translate("Validation", "The proxy-provider \"%1\" was not read.").arg(name));
                continue;
            }
            found.issues << WarningNote(QCoreApplication::translate("Validation", "The proxy-provider \"%1\" was not downloaded; add it as a subscription: %2").arg(name, url));
            found.subscriptions << LinkedSubscription{name, url};
        }
        return found;
    }

    void importDocument(std::string_view text, Collector &collector) {
        const auto document = yamlOf(text);
        YamlMerge merge(text);
        const auto *proxies = merge.valueOf(document, "proxies");
        const auto *section = merge.valueOf(document, "proxy-providers");
        auto providers = section != nullptr ? providersOf(*section) : Providers();
        const bool hasProxies = proxies != nullptr && proxies->is_sequence() && !proxies->empty();
        if (!hasProxies) {
            providers.issues.prepend(ErrorNote(section != nullptr
                ? QCoreApplication::translate("Validation", "This Clash config only lists proxy-providers, which are not downloaded. Add each provider's URL as a subscription instead.")
                : QCoreApplication::translate("Validation", "This Clash config has no proxies list.")));
        }
        if (!providers.issues.isEmpty()) collector.remark({}, std::move(providers.issues), std::move(providers.subscriptions));
        if (!hasProxies) return;
        int number = 0;
        for (const auto &entry : proxies->as_seq()) importEntryOf(entry, ++number, merge, collector);
    }
}

    void ImportClash(std::string_view text, Collector &collector) {
        const auto failure = failureIn([&] { importDocument(text, collector); });
        if (!failure) return;
        const auto reason = failure->isEmpty() ? QCoreApplication::translate("Validation", "Could not read the Clash config.")
                                               : QCoreApplication::translate("Validation", "Could not read the Clash config: %1.").arg(*failure);
        collector.remark({}, {ErrorNote(reason)});
    }
}
