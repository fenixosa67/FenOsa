// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayXdns.h"

#include <QHash>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <optional>

#include "include/base/Json.h"
#include "include/configs/common/ResolverSource.h"
#include "include/configs/common/XrayFinalmask.h"
#include "include/configs/common/XrayObject.h"
#include "include/configs/common/XrayOutbound.h"
#include "include/configs/common/XrayReport.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/custom.h"
#include "include/configs/outbounds/xrayVless.h"
#include "include/database/entities/Profile.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        bool isXdnsMask(const QJsonObject &mask) {
            return XrayMaskType(mask) == "xdns"_L1;
        }

        QJsonArray xrayList(const QJsonObject &object, const QString &name) {
            return XrayPointer(object, name).toArray();
        }

        QStringList xdnsSettingsNames(const QJsonObject &settings) {
            QStringList names;
            for (const auto &domain : xrayList(settings, u"domains"_s)) {
                for (const auto &name : xrayList(domain.toObject(), u"names"_s)) {
                    if (const auto text = name.toString().trimmed(); !text.isEmpty()) names << text;
                }
            }
            return names;
        }

        // --- Old forms ---

        // "name[:txt|a|aaaa]". Such a tunnel always asked with 1232 bytes of EDNS0.
        std::optional<QJsonObject> xdnsDomainFromText(const QString &written) {
            static const QHash<QString, int> types{{u""_s, 16}, {u"txt"_s, 16}, {u"a"_s, 1}, {u"aaaa"_s, 28}};
            auto name = written.trimmed();
            QString type;
            if (const auto colon = name.lastIndexOf(u':'); colon >= 0) {
                type = name.mid(colon + 1).toLower();
                name.truncate(colon);
            }
            while (name.startsWith(u'.')) name.remove(0, 1);
            while (name.endsWith(u'.')) name.chop(1);
            if (name.isEmpty() || !types.contains(type)) return std::nullopt;
            return QJsonObject{{u"names"_s, QJsonArray{name}}, {u"types"_s, QJsonArray{types.value(type)}}, {u"edns0"_s, 1232}};
        }

        class XdnsDomains {
        public:
            void add(const QJsonObject &domain) {
                for (const auto &name : domain.value("names"_L1).toArray()) {
                    if (name.isString()) names.insert(XrayLower(name.toString()));
                }
                list.append(domain);
            }
            void addNew(const QJsonObject &domain) {
                if (!names.contains(XrayLower(domain["names"_L1][0].toString()))) add(domain);
            }
            QJsonArray list;

        private:
            QSet<QString> names;
        };

        void upgradeXdnsDomain(const QJsonValue &written, XdnsDomains &domains) {
            if (written.isString()) {
                if (const auto domain = xdnsDomainFromText(written.toString())) domains.addNew(*domain);
                return;
            }
            if (!written.isObject()) return;
            auto domain = written.toObject();
            if (domain.contains("name"_L1)) {
                const auto name = domain.take("name"_L1).toString().trimmed();
                auto names = domain.value("names"_L1).toArray();
                if (!name.isEmpty() && !names.contains(name)) names.prepend(name);
                domain.insert("names"_L1, names);
            }
            domains.add(domain);
        }

        bool isOldXdnsDomain(const QJsonValue &domain) {
            return domain.isString() || domain.toObject().contains("name"_L1);
        }

        bool isOldXdnsResolver(const QJsonValue &resolver) {
            return resolver.isString() || (resolver.isObject() && !resolver.toObject().contains("addrs"_L1));
        }

        // The address of an old resolver. Its text form, "domain+udp://address", also names a domain.
        QString oldXdnsResolverAddress(const QJsonValue &resolver, XdnsDomains &domains) {
            if (resolver.isString()) {
                const auto text = resolver.toString();
                const auto plus = text.indexOf("+udp://"_L1);
                const auto address = plus < 0 ? QString() : text.mid(plus + 7).trimmed();
                const auto domain = address.isEmpty() ? std::nullopt : xdnsDomainFromText(text.left(plus));
                if (!domain) return {};
                domains.addNew(*domain);
                return "udp://"_L1 + address;
            }
            const auto type = resolver["type"_L1].toString().trimmed().toLower();
            const auto address = resolver["settings"_L1]["addr"_L1].toString().trimmed();
            const bool isKnown = type == "udp"_L1 || type == "tcp"_L1;
            return isKnown && !address.isEmpty() ? type + "://"_L1 + address : QString();
        }

        // --- Checks ---

        QString brutalProblem(const QJsonObject &quic) {
            if (XrayLower(XrayPlain(quic, u"congestion"_s).toString()) != "brutal"_L1) return {};
            return ValidationText::tr("Xray takes brutal only for Hysteria; use force-brutal, bbr or reno.");
        }

        // Xray writes its questions with 32 letters and digits. Empty is the usual set.
        bool isXdnsAlphabet(const QString &alphabet) {
            const auto letters = XrayLower(alphabet);
            const auto isUsable = [](QChar letter) { return (letter >= u'a' && letter <= u'z') || (letter >= u'0' && letter <= u'9'); };
            const bool isDistinct = QSet<QChar>(letters.begin(), letters.end()).size() == letters.size();
            return letters.isEmpty() || (letters.size() == 32 && isDistinct && std::all_of(letters.begin(), letters.end(), isUsable));
        }

        void checkXdnsDomain(QJsonObject domain, const QString &at, Validation::Issues &issues) {
            static const QStringList known{u"names"_s, u"lenlimit"_s, u"labellimit"_s, u"types"_s, u"edns0"_s, u"alphabet"_s};
            const XrayReport report(issues, at);
            for (const auto &key : domain.keys()) {
                if (known.contains(XrayLower(key))) continue;
                report.warning(key, ValidationText::tr("Xray does not know this xdns domain setting, so it ignores it."), key);
            }
            QString key = u"alphabet"_s;
            const auto alphabet = XrayObject(domain).plain(key, &key);
            // Xray looks at the letters once it has a name to write with them. What is no text it cannot read at all.
            const bool isUsed = !xrayList(domain, u"names"_s).isEmpty();
            if (alphabet.isUndefined() || (alphabet.isString() && (!isUsed || isXdnsAlphabet(alphabet.toString())))) return;
            report.error(key, ValidationText::tr("Must be 32 different letters or digits, the same as on the server; leave it out for the default."),
                         alphabet.toVariant().toString());
        }

        // About TLS of a DNS server over HTTPS.
        void checkXdnsTls(const QJsonValue &config, const XrayReport &report) {
            if (!config.isObject()) {
                report.error(u"tlsConfig"_s, ValidationText::tr("A DoH resolver needs \"tlsConfig\", for example \"tlsConfig\": {\"serverName\": \"dns.google\"}."));
                return;
            }
            const auto tls = config.toObject();
            const auto alpn = XrayPointer(tls, u"alpn"_s);
            const bool isH3 = alpn.isString() ? alpn.toString() == "h3"_L1 : alpn.toArray() == QJsonArray{u"h3"_s};
            const auto isSet = [&tls](const QString &key) { return !XrayPlain(tls, key).toString().trimmed().isEmpty(); };
            if (isH3 || isSet(u"serverName"_s) || isSet(u"pinnedPeerCertSha256"_s) || isSet(u"verifyPeerCertByName"_s)) return;
            if (XrayPlain(tls, u"allowInsecure"_s).toBool()) return;
            report.warning(u"tlsConfig.serverName"_s,
                           ValidationText::tr("Set \"serverName\" in tlsConfig: over HTTP/2 Xray does not take it from the URL, so the TLS handshake fails."));
        }

        // True when it has an address.
        bool checkXdnsResolver(const QJsonObject &resolver, const XrayReport &report) {
            bool hasAddress = false, isDoh = false;
            for (const auto &item : xrayList(resolver, u"addrs"_s)) {
                const auto address = item.toString().trimmed();
                if (address.isEmpty()) continue;
                hasAddress = true;
                const auto mark = address.indexOf("://"_L1);
                const auto scheme = mark < 0 ? u"udp"_s : address.left(mark).toLower();
                isDoh |= scheme == "https"_L1;
                if (scheme == "udp"_L1 || scheme == "tcp"_L1 || scheme == "https"_L1) continue;
                report.error(u"addrs"_s, ValidationText::tr("Use udp://, tcp:// or https:// resolver addresses."), address);
            }
            // Refused whether or not QUIC would be used.
            report.error(u"quicConfig.congestion"_s, brutalProblem(XrayPointer(resolver, u"quicConfig"_s).toObject()));
            if (isDoh) checkXdnsTls(XrayPointer(resolver, u"tlsConfig"_s), report);
            return hasAddress;
        }

        void checkXdnsMask(QJsonObject mask, const QString &at, bool hasOwnResolvers, Validation::Issues &issues) {
            QString key = u"settings"_s;
            const auto settings = XrayObject(mask).pointer(key, &key).toObject();
            const auto base = at + key + u'.';
            const XrayReport report(issues, base);
            if (xdnsSettingsNames(settings).isEmpty()) {
                report.error(u"domains"_s, ValidationText::tr("Add the tunnel domain the server answers for, for example \"domains\": [{\"names\": [\"t.example.com\"]}]."));
            }
            const auto domains = xrayList(settings, u"domains"_s);
            for (qsizetype i = 0; i < domains.size(); ++i) checkXdnsDomain(domains.at(i).toObject(), u"%1domains[%2]."_s.arg(base).arg(i), issues);

            bool hasResolver = hasOwnResolvers;
            const auto resolvers = xrayList(settings, u"resolvers"_s);
            for (qsizetype i = 0; i < resolvers.size(); ++i) {
                hasResolver |= checkXdnsResolver(resolvers.at(i).toObject(), {issues, u"%1resolvers[%2]."_s.arg(base).arg(i)});
            }
            if (hasResolver) return;
            report.warning(u"resolvers"_s, ValidationText::tr("Add a DNS resolver to send the tunnel's queries through, for example \"resolvers\": [{\"addrs\": [\"udp://8.8.8.8:53\"]}]; without one Xray cannot connect."));
        }

        // Over HTTPS each address is a resolver of its own, since TLS needs a name to ask for.
        QJsonArray xdnsResolversFor(const QJsonArray &addresses, const QJsonObject &settings) {
            QHash<QString, QJsonObject> known;
            for (const auto &item : xrayList(settings, u"resolvers"_s)) {
                auto resolver = item.toObject();
                const auto listed = xrayList(resolver, u"addrs"_s);
                RemoveXrayKeys(resolver, u"addrs"_s);
                for (const auto &address : listed) {
                    const auto key = XdnsResolverAddress(address.toString());
                    if (!key.isEmpty() && !known.contains(key)) known.insert(key, resolver);
                }
            }
            QJsonArray plain, resolvers;
            for (const auto &item : addresses) {
                const auto address = item.toString();
                if (!address.startsWith("https://"_L1)) {
                    plain.append(address);
                    continue;
                }
                const QJsonObject usual{{u"tlsConfig"_s, QJsonObject{{u"serverName"_s, QUrl(address).host(QUrl::EncodeUnicode)}}}};
                auto resolver = known.value(address, usual);
                resolver.insert(u"addrs"_s, QJsonArray{address});
                resolvers.append(resolver);
            }
            if (!plain.isEmpty()) resolvers.prepend(QJsonObject{{u"addrs"_s, plain}});
            return resolvers;
        }
    }

    bool XrayFinalmaskHasXdns(const QJsonObject &finalmask) {
        const auto masks = xrayList(finalmask, u"udp"_s);
        return std::any_of(masks.begin(), masks.end(), [](const QJsonValue &mask) { return isXdnsMask(mask.toObject()); });
    }

    QStringList XrayXdnsNames(const QJsonObject &finalmask) {
        QStringList names;
        for (const auto &mask : xrayList(finalmask, u"udp"_s)) {
            if (isXdnsMask(mask.toObject())) names << xdnsSettingsNames(XrayPointer(mask.toObject(), u"settings"_s).toObject());
        }
        return names;
    }

    int XrayXdnsOutboundCount(const Profile &profile) {
        const auto hasXdns = [](const QJsonValue &stream) { return XrayFinalmaskHasXdns(stream["finalmask"_L1].toObject()); };
        if (const auto *vless = profile.XrayVLESS()) {
            const auto &stream = vless->streamSetting;
            const bool isXhttp = NormalizeXrayNetwork(stream.network) == "xhttp"_L1;
            if (XrayFinalmaskHasXdns(stream.finalmask) || (isXhttp && hasXdns(QString2QJsonObject(stream.xhttp.downloadSettings)))) return 1;
        }
        const auto *custom = profile.Custom();
        if (custom == nullptr) return 0;
        const auto traits = custom->traits();
        if (!traits.isOnXray && !traits.isWholeXrayConfig) return 0;
        const auto config = QString2QJsonObject(custom->config);
        const auto outbounds = traits.isWholeXrayConfig ? config.value("outbounds"_L1).toArray() : QJsonArray{config};
        return static_cast<int>(std::count_if(outbounds.begin(), outbounds.end(), [&hasXdns](const QJsonValue &outbound) {
            const auto leg = XrayDownloadLeg(outbound.toObject());
            return hasXdns(outbound["streamSettings"_L1]) || std::any_of(leg.begin(), leg.end(), [&](const QJsonObject &part) { return hasXdns(part); });
        }));
    }

    void UpgradeXdnsSettings(QJsonObject &mask) {
        auto settings = mask.value("settings"_L1).toObject();
        const auto oldDomains = settings.value("domains"_L1).toArray(), oldResolvers = settings.value("resolvers"_L1).toArray();
        const bool isOld = std::any_of(oldDomains.begin(), oldDomains.end(), &isOldXdnsDomain)
                           || std::any_of(oldResolvers.begin(), oldResolvers.end(), &isOldXdnsResolver);
        if (!isOld) return;

        XdnsDomains domains;
        for (const auto &domain : oldDomains) upgradeXdnsDomain(domain, domains);
        QJsonArray resolvers;
        for (const auto &resolver : oldResolvers) {
            if (!isOldXdnsResolver(resolver)) resolvers.append(resolver);
            else if (const auto address = oldXdnsResolverAddress(resolver, domains); !address.isEmpty()) {
                resolvers.append(QJsonObject{{u"addrs"_s, QJsonArray{address}}});
            }
        }
        settings.insert("domains"_L1, domains.list);
        if (resolvers.isEmpty()) settings.remove("resolvers"_L1);
        else settings.insert("resolvers"_L1, resolvers);
        mask.insert("settings"_L1, settings);
    }

    void SetXrayXdnsResolvers(QJsonObject &finalmask, const QJsonArray &addresses) {
        EditXrayItems(finalmask, u"udp"_s, [&addresses](QJsonObject &mask, const QString &) {
            if (!isXdnsMask(mask)) return false;
            auto settings = XrayPointer(mask, u"settings"_s).toObject();
            XrayObject(settings).set(u"resolvers"_s, xdnsResolversFor(addresses, settings));
            XrayObject(mask).set(u"settings"_s, settings);
            return true;
        });
    }

    namespace Checks {
        QString XrayCongestion(const QJsonObject &quic) {
            return brutalProblem(quic);
        }

        void XrayFinalmask(Validation::Issues &issues, const QString &at, const QJsonObject &finalmask, bool hasOwnResolvers) {
            auto copy = finalmask;
            QString key = u"udp"_s;
            const auto masks = XrayObject(copy).pointer(key, &key).toArray();
            qsizetype firstXdns = -1;
            bool isReported = false;
            for (qsizetype i = 0; i < masks.size(); ++i) {
                const auto mask = masks.at(i).toObject();
                const auto type = XrayMaskType(mask);
                if (firstXdns >= 0 && !isReported && type != "filter"_L1) {
                    XrayReport(issues, at).error(u"%1[%2].type"_s.arg(key).arg(firstXdns),
                        ValidationText::tr("The xdns mask must be the last udp mask: it sends the DNS queries itself, so Xray skips the masks after it."));
                    isReported = true;
                }
                if (type != "xdns"_L1) continue;
                if (firstXdns < 0) firstXdns = i;
                checkXdnsMask(mask, u"%1%2[%3]."_s.arg(at, key).arg(i), hasOwnResolvers, issues);
            }
        }
    }
}
