// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/dnstt.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // A slipnet:// link is a list with "|" between its fields, in base64. These are the places in it, as SlipNet's ConfigExporter.kt
        // writes them; a new version of the list only adds to the end.
        enum class SlipField {
            Version, Type, Name, Domain, Resolvers,
            PublicKey = 11, SocksUser, SocksPassword, HasSsh, SshUser, SshPassword,
            DohAddress = 21, Carrier, SshLogin, SshKey, SshPassphrase,
            IsLocked = 31,
            HidesResolvers = 36, HiddenResolvers,
            IsCompatible = 41, RecordType, NameLength, Rate, IdleTimeout, Keepalive,
            ClientIdSize = 49,
            Strategy = 60,
        };

        class SlipFields {
        public:
            explicit SlipFields(const QString &text) : list(text.split(u'|')) {}

            // Empty for one that the version does not have yet.
            [[nodiscard]] QString text(SlipField field) const { return exact(field).trimmed(); }
            [[nodiscard]] QString exact(SlipField field) const { return list.value(static_cast<int>(field)); }
            [[nodiscard]] QString name(SlipField field) const { return text(field).toLower(); }
            [[nodiscard]] bool isOn(SlipField field) const { return text(field) == "1"_L1; }
            // Some settings have a value that stands for the usual one.
            [[nodiscard]] QString unless(SlipField field, const QStringList &usual) const {
                const auto given = name(field);
                return usual.contains(given) ? QString() : given;
            }
            [[nodiscard]] qsizetype size() const { return list.size(); }

        private:
            QStringList list;
        };

        bool refuseSlipNet(const QString &field, const QString &message, const QString &value = {}) {
            ParseDiag::Error(field, message, value);
            return false;
        }

        bool isSlipNetReadable(const SlipFields &fields) {
            const int version = fields.text(SlipField::Version).toInt();
            const auto link = u"link"_s;
            if (version < 16) return refuseSlipNet(link, ValidationText::tr("This SlipNet link version is not supported."), fields.text(SlipField::Version).left(16));
            const int needed = version >= 28 ? 79 : version >= 22 ? 60 : version >= 20 ? 50 : 36;
            if (fields.size() < needed) return refuseSlipNet(link, ValidationText::tr("The link is damaged: it is shorter than its version allows."));
            if (version > 30) {
                ParseDiag::Warn(link, ValidationText::tr("This link comes from a newer SlipNet version; check the imported settings."), fields.text(SlipField::Version));
            }
            // SlipNet itself only gives such a profile away encrypted.
            if (fields.isOn(SlipField::IsLocked)) return refuseSlipNet(link, ValidationText::tr("Locked SlipNet profiles cannot be imported."));
            return true;
        }

        // The kind of resolver, or empty for one that is asked over HTTPS.
        QString slipResolverType(const SlipFields &fields) {
            static const QHash<QString, QString> types{
                {QString(), u"udp"_s}, {u"udp"_s, u"udp"_s}, {u"tcp"_s, u"tcp"_s}, {u"dot"_s, u"tls"_s}, {u"tls"_s, u"tls"_s}, {u"doh"_s, {}}, {u"https"_s, {}},
            };
            const auto carrier = fields.name(SlipField::Carrier);
            if (!types.contains(carrier)) {
                ParseDiag::Warn(u"resolvers"_s, ValidationText::tr("The resolver's transport is unknown, so it is used over UDP."), carrier.left(16));
            }
            return types.value(carrier, u"udp"_s);
        }

        // "host:port:authoritative" as a line of ours. The last part is for another kind of tunnel.
        QString slipResolverLine(const QString &entry, const QString &type) {
            auto parts = entry.trimmed().split(u':');
            if (parts.size() > 2) parts.removeLast();
            bool isNumber = false;
            int port = parts.size() > 1 ? parts.takeLast().trimmed().toInt(&isNumber) : 0;
            if (!isNumber) port = 53;
            const auto host = parts.join(u':').trimmed();
            if (host.isEmpty() || port < 1 || port > 65535) return {};
            // SlipNet does the same when the port was left as it is for plain DNS.
            if (type == "tls"_L1 && port == 53) port = 853;
            return DnsttResolverObjectLine({{u"type"_s, type}, {u"server"_s, host}, {u"server_port"_s, port}}, nullptr, nullptr);
        }

        QStringList slipResolvers(const SlipFields &fields) {
            const auto type = slipResolverType(fields);
            if (type.isEmpty()) {
                // SlipNet asks Google when no server is named.
                const auto address = fields.text(SlipField::DohAddress);
                return {address.isEmpty() ? u"https://dns.google/dns-query"_s : address};
            }
            const auto hidden = fields.isOn(SlipField::HidesResolvers) ? fields.text(SlipField::HiddenResolvers) : QString();
            QStringList lines;
            for (const auto &entry : (hidden.isEmpty() ? fields.text(SlipField::Resolvers) : hidden).split(u',', Qt::SkipEmptyParts)) {
                lines << slipResolverLine(entry, type);
            }
            lines.removeAll(QString());
            return lines;
        }

        // The key is a PEM block, that in base64, or only what stands inside the block.
        QString slipSshKey(const QString &text) {
            constexpr auto start = "-----BEGIN "_L1;
            if (text.contains(start)) return text;
            const auto unpacked = QString::fromUtf8(DnsTunnelBase64(text)).trimmed();
            const auto key = unpacked.contains(start) ? unpacked : DnstPrivateKeyPem(text);
            if (key.isEmpty() && !text.isEmpty()) {
                ParseDiag::Warn(u"ssh_private_key"_s, ValidationText::tr("The SSH private key in the link could not be read; it was ignored."));
            }
            return key;
        }

        QString slipSshPassphrase(const QString &text) {
            const auto unpacked = DnsTunnelBase64(text);
            if (unpacked.isEmpty() && !text.isEmpty()) {
                ParseDiag::Warn(u"ssh_private_key_passphrase"_s, ValidationText::tr("The SSH key passphrase in the link could not be read; it was ignored."));
            }
            return QString::fromUtf8(unpacked);
        }

        void readSlipSsh(const SlipFields &fields, dnstt &into) {
            into.backend = u"ssh"_s;
            into.ssh_user = fields.text(SlipField::SshUser);
            if (fields.text(SlipField::SshLogin) != "key"_L1) {
                into.ssh_password = fields.exact(SlipField::SshPassword);
                return;
            }
            into.ssh_private_key = slipSshKey(fields.text(SlipField::SshKey));
            into.ssh_private_key_passphrase = slipSshPassphrase(fields.text(SlipField::SshPassphrase));
        }

        void readSlipVayDns(const SlipFields &fields, dnstt &into) {
            const auto zero = u"0"_s;
            const auto readNumber = [&](const QString &field, const QString &text, int &number) {
                if (!text.isEmpty() && AcceptOptional(field, Validation::Int(text, 1, 253), text)) number = text.toInt();
            };
            const auto readSeconds = [&](const QString &field, const QString &text, QString &duration) {
                if (!text.isEmpty() && AcceptOptional(field, TunnelDuration()(text + u's'), text)) duration = text + u's';
            };
            into.dnstt_compat = fields.isOn(SlipField::IsCompatible);
            readNumber(u"max_qname_len"_s, fields.unless(SlipField::NameLength, {zero, u"101"_s}), into.max_qname_len);
            readSeconds(u"idle_timeout"_s, fields.unless(SlipField::IdleTimeout, {zero}), into.idle_timeout);
            readSeconds(u"keepalive_interval"_s, fields.unless(SlipField::Keepalive, {zero}), into.keepalive_interval);

            bool isNumber = true;
            const auto rate = fields.text(SlipField::Rate);
            const double queries = rate.isEmpty() ? 0 : rate.toDouble(&isNumber);
            if (AcceptOptional(u"rps"_s, isNumber ? Checks::DnsttRate(queries) : ValidationText::tr("Must be a number."), rate)) into.rps = queries;

            // DNSTT has these two fixed.
            if (into.dnstt_compat) return;
            const auto type = fields.unless(SlipField::RecordType, {u"txt"_s});
            if (AcceptOptional(u"record_type"_s, Checks::DnsttRecordType(type, false), type)) into.record_type = type;
            readNumber(u"client_id_size"_s, fields.unless(SlipField::ClientIdSize, {zero}), into.client_id_size);
        }
    }

    bool dnstt::readSlipNet(const QString &link) {
        const auto bytes = DnsTunnelBase64(link.section(u'#', 0, 0).sliced("slipnet://"_L1.size()).trimmed());
        if (bytes.isEmpty()) return refuseSlipNet(u"link"_s, ValidationText::tr("The link is damaged: its payload is not valid base64."));
        const SlipFields fields(QString::fromUtf8(bytes));
        if (!isSlipNetReadable(fields)) return false;

        auto type = fields.name(SlipField::Type);
        const bool isOverSsh = type.endsWith("_ssh"_L1);
        if (isOverSsh) type.chop(4);
        if (type == "sayedns"_L1) {
            type = u"dnstt"_s;
            ParseDiag::Warn(u"mode"_s, ValidationText::tr("NoizDNS was imported as plain DNSTT: its server accepts that, but without NoizDNS's DPI evasion."));
        }
        if (type != "dnstt"_L1 && type != "vaydns"_L1) {
            return refuseSlipNet(u"mode"_s, ValidationText::tr("This SlipNet profile type is not supported."), fields.text(SlipField::Type).left(32));
        }

        mode = type;
        name = fields.text(SlipField::Name);
        domain = toAceHost(fields.text(SlipField::Domain));
        public_key = fields.name(SlipField::PublicKey);
        takeResolvers(slipResolvers(fields), ResolverFlavor::Dnstt);
        // Whatever else is named there, and older versions name nothing, SlipNet asks all resolvers at once.
        if (fields.text(SlipField::Strategy) != "roundrobin"_L1) resolver_strategy = u"fanout"_s;

        if (isOverSsh || fields.isOn(SlipField::HasSsh)) {
            readSlipSsh(fields, *this);
        } else {
            backend = u"socks"_s;
            socks_username = fields.text(SlipField::SocksUser);
            socks_password = fields.exact(SlipField::SocksPassword);
        }
        if (isVayDns()) readSlipVayDns(fields, *this);
        return true;
    }
} // namespace Configs
