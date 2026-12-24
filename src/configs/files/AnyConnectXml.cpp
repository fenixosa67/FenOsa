// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/files/VpnFiles.h"

#include "include/configs/files/VpnFileParts.h"
#include "include/configs/outbounds/openconnect.h"

#include <QObject>
#include <QXmlStreamReader>

#include <optional>

namespace Configs::AnyConnectXml {
    namespace {
        // <HostEntry>
        struct Host {
            QString name;
            QString address;
            QString userGroup;
            QString protocol;
            QStringList fingerprints;
        };

        bool isNamed(const QXmlStreamReader &xml, QLatin1String name) { return xml.name().compare(name, Qt::CaseInsensitive) == 0; }

        // From the start of the entry to its end.
        Host readHost(QXmlStreamReader &xml) {
            static constexpr struct {
                QLatin1String element;
                QString Host::*field;
            } fields[] = {
                {QLatin1String("HostName"), &Host::name},
                {QLatin1String("HostAddress"), &Host::address},
                {QLatin1String("UserGroup"), &Host::userGroup},
                {QLatin1String("PrimaryProtocol"), &Host::protocol},
            };
            Host host;
            while (xml.readNextStartElement()) {
                const auto element = xml.name().toString();
                const auto text = xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                if (text.isEmpty()) continue;
                if (element.endsWith(QLatin1String("CertificateHash"), Qt::CaseInsensitive)) host.fingerprints << text;
                for (const auto &known : fields) {
                    if (element.compare(known.element, Qt::CaseInsensitive) == 0) host.*known.field = text;
                }
            }
            return host;
        }

        // Nothing when the profile is refused.
        std::optional<QList<Host>> readHosts(const QString &text, const VpnFile::Remarks &remarks) {
            QXmlStreamReader xml(text);
            QList<Host> hosts;
            while (!xml.atEnd()) {
                const auto token = xml.readNext();
                // Only a DTD can declare entities, and the profile may come from anybody.
                if (token == QXmlStreamReader::DTD) {
                    remarks.add(QObject::tr("An AnyConnect profile carrying a DTD is not accepted."));
                    return {};
                }
                if (token == QXmlStreamReader::StartElement && isNamed(xml, QLatin1String("HostEntry"))) hosts << readHost(xml);
            }
            if (xml.hasError()) {
                remarks.add(QObject::tr("Malformed AnyConnect profile: %1").arg(xml.errorString()));
                return {};
            }
            if (hosts.isEmpty()) {
                remarks.add(QObject::tr("The AnyConnect profile lists no host entry."));
                return {};
            }
            return hosts;
        }

        bool fill(openconnect &out, const Host &host, const VpnFile::Remarks &remarks) {
            const auto address = host.address.isEmpty() ? host.name : host.address;
            if (address.isEmpty()) {
                remarks.add(QObject::tr("Skipped a host entry without an address."));
                return false;
            }
            // The settings of IPsec stand inside the same element, so more text may follow.
            if (host.protocol.startsWith(QLatin1String("IPsec"), Qt::CaseInsensitive)) {
                remarks.add(QObject::tr("Skipped \"%1\": IKEv2/IPsec is not spoken by the OpenConnect endpoint.").arg(address));
                return false;
            }
            out.flavor = QStringLiteral("anyconnect");
            out.SetServerUrl(address);
            if (out.server.isEmpty()) {
                remarks.add(QObject::tr("Skipped an unreadable host address: %1").arg(address));
                return false;
            }
            out.name = host.name.isEmpty() ? address : host.name;
            if (!host.userGroup.isEmpty()) out.server_path = host.userGroup;
            out.tls->peer_fingerprint << host.fingerprints;
            return true;
        }
    }
}

namespace Configs {
    bool ParseAnyConnectXml(const QString &xml, QList<std::shared_ptr<openconnect>> &out, QStringList *problems) {
        const VpnFile::Remarks remarks(problems);
        const auto hosts = AnyConnectXml::readHosts(xml, remarks);
        if (!hosts) return false;
        for (const auto &host : *hosts) {
            const auto server = std::make_shared<openconnect>();
            if (AnyConnectXml::fill(*server, host, remarks)) out << server;
        }
        return !out.isEmpty();
    }

    bool VpnFile::ReadAnyConnectHost(const QString &xml, openconnect &out, const Remarks &remarks) {
        const auto hosts = AnyConnectXml::readHosts(xml, remarks);
        if (!hosts) return false;
        for (const auto &host : *hosts) {
            if (AnyConnectXml::fill(out, host, remarks)) return true;
        }
        remarks.add(QObject::tr("The AnyConnect profile has no host entry this endpoint can use."));
        return false;
    }
}
