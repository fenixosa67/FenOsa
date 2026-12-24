// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/ShadowsocksPlugin.h"

#include <QHash>
#include <QStringList>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr auto obfsPlugin = "obfs-local"_L1;
        constexpr auto v2rayPlugin = "v2ray-plugin"_L1;

        // Other programs know the same two by other names.
        QString corePluginName(const QString &text) {
            const auto name = text.trimmed();
            if (name == "simple-obfs"_L1 || name == "obfs"_L1) return obfsPlugin;
            return name == "xray-plugin"_L1 ? QString(v2rayPlugin) : name;
        }

        struct PluginOptions {
            QHash<QString, QString> values;
            QString problem;
        };

        // Up to one of the signs in `ends`. False: the text ends with a backslash.
        bool readOptionText(const QString &text, qsizetype &at, QLatin1StringView ends, QString &into) {
            for (; at < text.size() && !ends.contains(text.at(at)); ++at) {
                if (text.at(at) == u'\\' && ++at == text.size()) return false;
                into += text.at(at);
            }
            return true;
        }

        // As the core reads them: a word without a value is "1", and of two equal keys the first counts.
        PluginOptions parsedOptions(const QString &text) {
            PluginOptions options;
            for (qsizetype at = 0; at < text.size(); ++at) {
                QString key, value;
                bool isWhole = readOptionText(text, at, "=;"_L1, key);
                if (isWhole && key.isEmpty()) return {{}, ValidationText::tr("Every option needs a name, as in obfs=http;obfs-host=example.com.")};
                if (at < text.size() && text.at(at) == u'=') isWhole = readOptionText(text, ++at, ";"_L1, value);
                else value = u"1"_s;
                if (!isWhole) return {{}, ValidationText::tr("A backslash at the end has nothing to escape.")};
                if (!options.values.contains(key)) options.values.insert(key, value);
            }
            return options;
        }

        QString pluginOption(const QString &key, const QString &value) {
            QString escaped;
            for (const auto c : value) {
                if (c == u'\\' || c == u';' || c == u'=') escaped += u'\\';
                escaped += c;
            }
            return key + u'=' + escaped;
        }

        // The core converts it in the way of Go: a sign and digits, nothing else.
        bool isGoNumber(const QString &text) {
            const auto digits = text.startsWith(u'+') ? text.sliced(1) : text;
            const bool hasTwoSigns = digits.size() < text.size() && digits.startsWith(u'-');
            return !hasTwoSigns && digits == digits.trimmed() && Validation::ToInt(digits).has_value();
        }

        QString obfsProblem(const QHash<QString, QString> &options) {
            const auto mode = options.value(u"obfs"_s, u"http"_s);
            const bool isKnown = mode == "http"_L1 || mode == "tls"_L1;
            return isKnown ? QString() : ValidationText::tr("Unknown obfs mode \"%1\". Use obfs=http or obfs=tls.").arg(mode);
        }

        QString v2rayProblem(const QHash<QString, QString> &options) {
            const auto mode = options.value(u"mode"_s, u"websocket"_s);
            if (mode == "quic"_L1) return {};
            if (mode != "websocket"_L1) return ValidationText::tr("Unknown mode \"%1\". Use mode=websocket or mode=quic.").arg(mode);
            return isGoNumber(options.value(u"mux"_s, u"1"_s)) ? QString() : ValidationText::tr("mux must be a whole number, for example mux=1.");
        }

        // What Clash sends when the entry names no host. The core would send another name, or none.
        QString disguiseHost(const std::string &host) {
            return host.empty() ? u"bing.com"_s : QString::fromStdString(host);
        }

        // A header takes precedence over the host, for the name in TLS as well.
        QString v2rayHost(const clash::V2rayPlugin &settings) {
            auto host = disguiseHost(settings.host);
            QStringList lost;
            for (const auto &[key, value] : settings.headers) {
                const auto name = QString::fromStdString(key);
                if (name.compare("Host"_L1, Qt::CaseInsensitive) != 0) lost << name;
                else if (!value.empty()) host = QString::fromStdString(value);
            }
            if (!lost.isEmpty()) {
                ParseDiag::Warn(u"plugin-opts.headers"_s,
                                ValidationText::tr("sing-box's v2ray-plugin sends no headers but Host, so these were dropped."), lost.join(", "_L1));
            }
            return host;
        }

        // The core's plugin knows only the system's authorities and shows no certificate of its own.
        bool isV2rayTlsUsable(const clash::V2rayPlugin &settings) {
            bool isUsable = true;
            const auto refuse = [&isUsable](const QString &key, const QString &message) {
                ParseDiag::Error(u"plugin-opts."_s + key, message);
                isUsable = false;
            };
            if (!settings.certificate.empty() || !settings.private_key.empty()) {
                refuse(u"certificate"_s, ValidationText::tr("sing-box's v2ray-plugin cannot send a client certificate, which this server asks for."));
            }
            if (settings.ech_opts && settings.ech_opts->enable) {
                refuse(u"ech-opts"_s, ValidationText::tr("sing-box's v2ray-plugin cannot use ECH, so the server name would be sent in the clear."));
            }
            if (!settings.fingerprint.empty()) {
                ParseDiag::Warn(u"plugin-opts.fingerprint"_s,
                                ValidationText::tr("sing-box's v2ray-plugin cannot pin the certificate, so it checks it against the system's CAs instead; a self-signed one fails."));
            } else if (settings.skip_cert_verify) {
                ParseDiag::Warn(u"plugin-opts.skip-cert-verify"_s,
                                ValidationText::tr("sing-box's v2ray-plugin always checks the certificate, so a self-signed one fails."));
            }
            if (!settings.name_cert_verify.empty()) {
                ParseDiag::Warn(u"plugin-opts.name-cert-verify"_s,
                                ValidationText::tr("sing-box's v2ray-plugin cannot check the certificate against this name, so it checks it against the server name instead."),
                                QString::fromStdString(settings.name_cert_verify));
            }
            return isUsable;
        }

        std::optional<ShadowsocksPlugin> v2rayFromClash(const clash::V2rayPlugin &settings) {
            if (settings.v2ray_http_upgrade) {
                ParseDiag::Error(u"plugin-opts.v2ray-http-upgrade"_s, ValidationText::tr("sing-box's v2ray-plugin cannot run HTTPUpgrade, which this server uses."));
            }
            QStringList options;
            if (settings.tls) options << u"tls"_s;
            options << pluginOption(u"host"_s, v2rayHost(settings));
            if (!settings.path.empty()) options << pluginOption(u"path"_s, QString::fromStdString(settings.path));
            if (!settings.mode.empty()) options << pluginOption(u"mode"_s, QString::fromStdString(settings.mode));
            if (settings.mux) options << (*settings.mux ? u"mux"_s : u"mux=0"_s);
            const bool isTlsUsable = !settings.tls || isV2rayTlsUsable(settings);
            if (!isTlsUsable || settings.v2ray_http_upgrade) return {};
            return ShadowsocksPlugin{v2rayPlugin, options.join(u';')};
        }

        ShadowsocksPlugin obfsFromClash(const clash::V2rayPlugin &settings) {
            QStringList options;
            if (!settings.mode.empty()) options << pluginOption(u"obfs"_s, QString::fromStdString(settings.mode));
            options << pluginOption(u"obfs-host"_s, disguiseHost(settings.host));
            return {obfsPlugin, options.join(u';')};
        }
    }

    ShadowsocksPlugin ShadowsocksPlugin::FromText(const QString &text) {
        const auto end = text.indexOf(u';');
        return end < 0 ? ShadowsocksPlugin{corePluginName(text), {}} : ShadowsocksPlugin{corePluginName(text.first(end)), text.sliced(end + 1).trimmed()};
    }

    std::optional<ShadowsocksPlugin> ShadowsocksPlugin::FromClash(const clash::Entry &entry) {
        if (entry.plugin.empty()) return ShadowsocksPlugin();
        if (entry.plugin == "obfs") return obfsFromClash(entry.plugin_opts);
        if (entry.plugin == "v2ray-plugin") return v2rayFromClash(entry.plugin_opts);
        const auto problem = entry.plugin == "shadow-tls" ? ShadowTlsInstead() : ValidationText::tr("Unsupported plugin; only obfs and v2ray-plugin work.");
        ParseDiag::Error(u"plugin"_s, problem, QString::fromStdString(entry.plugin));
        return {};
    }

    QString ShadowTlsInstead() {
        return ValidationText::tr("FenOsa runs Shadowsocks over ShadowTLS as a chain: add a ShadowTLS profile for this server, then a chain with that profile first and a Shadowsocks profile with this method and password second.");
    }

    namespace Checks {
        QString ShadowsocksPluginName(const QString &name) {
            return name == "shadow-tls"_L1 ? ShadowTlsInstead() : Validation::OneOf(name, {QString(), obfsPlugin, v2rayPlugin});
        }

        QString ShadowsocksPluginOptions(const ShadowsocksPlugin &plugin) {
            if (plugin.name.isEmpty()) return {};
            const auto [options, problem] = parsedOptions(plugin.options);
            if (!problem.isEmpty()) return problem;
            return plugin.name == obfsPlugin ? obfsProblem(options) : plugin.name == v2rayPlugin ? v2rayProblem(options) : QString();
        }
    }
} // namespace Configs
