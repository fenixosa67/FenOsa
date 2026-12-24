// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayOutbound.h"

#include <algorithm>
#include <cmath>

#include "include/configs/common/XrayObject.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        bool isXhttpName(const QString &network) {
            const auto name = XrayLower(network);
            return name == "xhttp"_L1 || name == "splithttp"_L1;
        }

        // "method" is the newer name of "network" and outranks it. Neither means tcp.
        QJsonValue streamNetwork(const XrayObject &stream, QString *at = nullptr) {
            const auto key = IsNothing(stream.pointer(u"method"_s)) ? u"network"_s : u"method"_s;
            return stream.pointer(key, at);
        }

        bool dialsXhttp(const XrayObject &stream) {
            return isXhttpName(streamNetwork(stream).toString());
        }

        void insideStream(QJsonObject &outbound, const XrayObject::Work &work, bool create = false) {
            XrayObject(outbound).inside(u"streamSettings"_s, work, create);
        }

        // xhttpSettings outrank splithttpSettings. "extra" replaces all that stands beside it.
        void insideDownloadLeg(XrayObject &stream, const XrayObject::Work &work) {
            const auto inSettings = [&work](XrayObject &xhttp) {
                const auto inLeg = [&work](XrayObject &holder) { holder.inside(u"downloadSettings"_s, work); };
                if (xhttp.has(u"extra"_s)) xhttp.insideLast(u"extra"_s, inLeg);
                else inLeg(xhttp);
            };
            if (!stream.inside(u"xhttpSettings"_s, inSettings)) stream.inside(u"splithttpSettings"_s, inSettings);
        }

        void setSockopt(XrayObject &stream, const QString &name, const QString &value) {
            stream.inside(u"sockopt"_s, [&](XrayObject &sockopt) { sockopt.set(name, value); }, true);
        }

        QString sockoptText(XrayObject &stream, const QString &name) {
            QString text;
            stream.inside(u"sockopt"_s, [&](const XrayObject &sockopt) { text = sockopt.plain(name).toString(); });
            return text;
        }

        void checkDownloadLeg(const XrayObject &leg, Validation::Issues &issues) {
            const auto fail = [&issues](const QString &at, const QString &message, const QString &value = {}) {
                issues.append({Validation::Severity::Error, at, message, value});
            };
            QString networkAt = leg.path() + "network"_L1, addressAt = leg.path() + "address"_L1, portAt = leg.path() + "port"_L1;
            if (const auto network = streamNetwork(leg, &networkAt); !network.isString() || !isXhttpName(network.toString())) {
                fail(networkAt, ValidationText::tr("The download leg must use XHTTP too: write \"network\": \"xhttp\"."), network.toString());
            }
            if (leg.pointer(u"address"_s, &addressAt).toString().trimmed().isEmpty()) {
                fail(addressAt, ValidationText::tr("Add the download server's address, for example \"address\": \"dl.example.com\"."));
            }
            const auto port = leg.plain(u"port"_s, &portAt).toDouble();
            if (port != std::floor(port) || port < 1 || port > 65535) {
                fail(portAt, ValidationText::tr("Must be a port number from 1 to 65535, written without quotes, for example \"port\": 443."));
            }
        }
    }

    void SetXrayDialerProxy(QJsonObject &outbound, const QString &tag) {
        const auto goThrough = [&tag](XrayObject &stream) { setSockopt(stream, u"dialerProxy"_s, tag); };
        insideStream(outbound, [&](XrayObject &stream) {
            goThrough(stream);
            insideDownloadLeg(stream, goThrough);
        }, true);
    }

    QStringList XrayDialerProxyTags(const QJsonObject &outbound) {
        QStringList tags;
        const auto collect = [&tags](XrayObject &stream) {
            if (const auto tag = sockoptText(stream, u"dialerProxy"_s); !tag.isEmpty() && !tags.contains(tag)) tags << tag;
        };
        auto copy = outbound;
        insideStream(copy, [&](XrayObject &stream) {
            collect(stream);
            if (dialsXhttp(stream)) insideDownloadLeg(stream, collect);
        });
        return tags;
    }

    bool StripXrayDialerState(QJsonObject &stream) {
        return EditXrayObjects(stream, u"sockopt"_s, [](QJsonObject &sockopt, const QString &) {
            const bool hadProxy = RemoveXrayKeys(sockopt, u"dialerProxy"_s);
            return RemoveXrayKeys(sockopt, u"domainStrategy"_s) || hadProxy;
        });
    }

    void BindXrayDownloadLeg(QJsonObject &outbound, const QString &interfaceName) {
        if (interfaceName.isEmpty()) return;
        insideStream(outbound, [&](XrayObject &stream) {
            insideDownloadLeg(stream, [&](XrayObject &leg) {
                if (sockoptText(leg, u"interface"_s).isEmpty()) setSockopt(leg, u"interface"_s, interfaceName);
            });
        });
    }

    void UseXraySystemCA(QJsonObject &outbound) {
        const auto trust = [](XrayObject &stream) {
            // Xray does not look at tlsSettings otherwise.
            if (XrayLower(stream.plain(u"security"_s).toString()) != "tls"_L1) return;
            stream.inside(u"tlsSettings"_s, [](XrayObject &tls) {
                if (tls.plain(u"useSystemCA"_s).isUndefined()) tls.set(u"useSystemCA"_s, true);
            }, true);
        };
        insideStream(outbound, [&](XrayObject &stream) {
            trust(stream);
            insideDownloadLeg(stream, trust);
        });
    }

    QList<QJsonObject> XrayDownloadLeg(const QJsonObject &outbound) {
        QList<QJsonObject> leg;
        auto copy = outbound;
        insideStream(copy, [&leg](XrayObject &stream) {
            if (dialsXhttp(stream)) insideDownloadLeg(stream, [&leg](const XrayObject &found) { leg = found.spellings(); });
        });
        return leg;
    }

    XrayLegProtection XrayDownloadLegProtection(const QList<QJsonObject> &leg, QString &server) {
        auto spellings = leg;
        XrayObject stream(spellings);
        server = stream.pointer(u"address"_s).toString();
        const auto security = XrayLower(stream.plain(u"security"_s).toString());
        if (security == "reality"_L1) return XrayLegProtection::Verified;
        if (security != "tls"_L1) return XrayLegProtection::Plain;
        bool isChecked = true;
        stream.inside(u"tlsSettings"_s, [&isChecked](const XrayObject &tls) {
            isChecked = !tls.plain(u"allowInsecure"_s).toBool()
                        || XrayTlsPinsPeer(tls.plain(u"pinnedPeerCertSha256"_s).toString(), tls.plain(u"verifyPeerCertByName"_s).toString());
        });
        return isChecked ? XrayLegProtection::Verified : XrayLegProtection::Unverified;
    }

    bool XrayTlsPinsPeer(const QString &pinnedPeerCertSha256, const QString &verifyPeerCertByName) {
        const auto entries = (pinnedPeerCertSha256 + u',' + verifyPeerCertByName).split(u',');
        return std::any_of(entries.begin(), entries.end(), [](const QString &entry) { return !entry.trimmed().isEmpty(); });
    }

    namespace Checks {
        void XrayXHTTPDownloadLeg(Validation::Issues &issues, const QString &at, const QJsonObject &outbound) {
            auto copy = outbound;
            XrayObject(copy, at).inside(u"streamSettings"_s, [&issues](XrayObject &stream) {
                if (dialsXhttp(stream)) insideDownloadLeg(stream, [&issues](const XrayObject &leg) { checkDownloadLeg(leg, issues); });
            });
        }
    }
}
