// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/DnsAddress.h"

#include <QHostAddress>
#include <QRegularExpression>

#include <optional>

#include "include/configs/build/Literals.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"
#include "include/validation/Validation.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Reads one address from left to right. The first step that fails leaves its reason.
        class AddressReader {
        public:
            explicit AddressReader(const QString &text) : text_(text.trimmed()) {}

            bool read() {
                if (text_.isEmpty()) return fail(ValidationText::tr("The DNS address is empty."));
                if (text_.startsWith("local"_L1, Qt::CaseInsensitive)) {
                    address.type = u"local"_s;
                    return true;
                }
                readScheme();
                if (address.type == "dhcp"_L1) return readInterface();
                return checkScheme() && readPath() && readHost() && readPort();
            }

            DnsAddress address;
            QString why;

        private:
            bool fail(const QString &reason) {
                why = reason;
                return false;
            }

            void readScheme() {
                const auto end = text_.indexOf("://"_L1);
                address.type = end < 0 ? u"udp"_s : text_.first(end).toLower();
                rest_ = end < 0 ? text_ : text_.sliced(end + 3);
            }

            bool readInterface() {
                static const QRegularExpression name(uR"(^[^\s/]+$)"_s);
                if (rest_.isEmpty()) return fail(ValidationText::tr("Name an interface after dhcp://, or use dhcp://auto."));
                if (!name.match(rest_).hasMatch()) {
                    return fail(ValidationText::tr("\"%1\" is not a valid interface name.").arg(rest_));
                }
                if (rest_.compare("auto"_L1, Qt::CaseInsensitive) != 0) address.iface = rest_;
                return true;
            }

            [[nodiscard]] bool isOverHttp() const { return address.type == "https"_L1 || address.type == "h3"_L1; }

            bool checkScheme() {
                static const QStringList plain = {u"udp"_s, u"tcp"_s, u"tls"_s, u"quic"_s};
                if (isOverHttp() || plain.contains(address.type)) return true;
                return fail(ValidationText::tr("\"%1\" is not a supported DNS scheme; use udp, tcp, tls, quic, https, h3, dhcp or local.")
                                .arg(address.type));
            }

            bool readPath() {
                const auto slash = rest_.indexOf(u'/');
                if (slash < 0) return true;
                if (!isOverHttp()) return fail(ValidationText::tr("Only https:// and h3:// DNS addresses take a path."));
                address.path = rest_.sliced(slash);
                rest_.truncate(slash);
                return true;
            }

            bool readHost() {
                if (rest_.startsWith(u'[')) return readBracketed();
                // More than one colon is an IPv6 address, and without brackets it has no port: its last
                // group would pass for one.
                if (rest_.count(u':') > 1) {
                    if (!Building::IsPlainIPv6(rest_, Building::Zone::Allowed)) {
                        return fail(ValidationText::tr("\"%1\" is not a valid IPv6 address; put it in brackets to add a port.").arg(rest_));
                    }
                    return take(rest_);
                }
                const auto colon = rest_.indexOf(u':');
                const auto host = colon < 0 ? rest_ : rest_.first(colon);
                if (colon >= 0) port_ = rest_.sliced(colon + 1);
                return checkHost(host) && take(host);
            }

            bool readBracketed() {
                const auto close = rest_.indexOf(u']');
                if (close < 0) return fail(ValidationText::tr("The IPv6 address is missing its closing bracket."));
                const auto host = rest_.sliced(1, close - 1);
                const auto tail = rest_.sliced(close + 1);
                if (!tail.isEmpty()) {
                    if (!tail.startsWith(u':')) {
                        return fail(ValidationText::tr("Only a port may follow a bracketed IPv6 address."));
                    }
                    port_ = tail.sliced(1);
                }
                if (!Building::IsPlainIPv6(host, Building::Zone::Allowed)) {
                    return fail(ValidationText::tr("\"%1\" is not a valid IPv6 address.").arg(host));
                }
                return take(host);
            }

            bool checkHost(const QString &host) {
                static const QRegularExpression looksLikeIPv4(u"^[0-9.]+$"_s);
                static const QRegularExpression name(
                    uR"(^(?=.{1,253}\.?$)[A-Za-z0-9_](?:[A-Za-z0-9_-]{0,61}[A-Za-z0-9_])?(?:\.[A-Za-z0-9_](?:[A-Za-z0-9_-]{0,61}[A-Za-z0-9_])?)*\.?$)"_s);
                if (host.isEmpty()) return fail(ValidationText::tr("The DNS server address is missing."));
                if (looksLikeIPv4.match(host).hasMatch()) {
                    if (Building::IsPlainIPv4(host)) return true;
                    return fail(ValidationText::tr("\"%1\" is not a valid IPv4 address.").arg(host));
                }
                if (name.match(toAceHost(host)).hasMatch()) return true;
                return fail(ValidationText::tr("\"%1\" is not a valid IP address or host name.").arg(host));
            }

            bool take(const QString &host) {
                address.server = toAceHost(host);
                return true;
            }

            bool readPort() {
                if (!port_) return true;
                if (port_->isEmpty()) return fail(ValidationText::tr("The port is missing after the colon."));
                const bool isNumber = port_->size() <= 5 && std::ranges::all_of(*port_, [](QChar c) { return c >= u'0' && c <= u'9'; });
                address.port = isNumber ? port_->toInt() : 0;
                if (address.port >= 1 && address.port <= 65535) return true;
                return fail(ValidationText::tr("\"%1\" is not a valid port; use a number from 1 to 65535.").arg(*port_));
            }

            QString text_;
            QString rest_;
            std::optional<QString> port_;
        };
    } // namespace

    bool ParseDnsAddress(const QString &text, DnsAddress *out, QString *why) {
        AddressReader reader(text);
        const bool isRead = reader.read();
        if (isRead && out != nullptr) *out = reader.address;
        if (!isRead && why != nullptr) *why = reader.why;
        return isRead;
    }

    QStringList SplitDnsAddresses(const QString &text) {
        auto addresses = Validation::Items(text, Validation::Split::Comma);
        addresses.removeDuplicates();
        return addresses;
    }

    QString NormalizeDnsAddressList(const QString &text) { return SplitDnsAddresses(text).join(", "_L1); }

    QString DnsAddressListProblem(const QString &text) {
        const auto addresses = SplitDnsAddresses(text);
        if (addresses.isEmpty()) return ValidationText::tr("The DNS address is empty.");
        for (qsizetype i = 0; i < addresses.size(); ++i) {
            QString why;
            if (ParseDnsAddress(addresses.at(i), nullptr, &why)) continue;
            if (addresses.size() == 1) return why;
            return ValidationText::tr("Server %1 (\"%2\"): %3").arg(QString::number(i + 1), addresses.at(i), why);
        }
        return {};
    }

    bool ParsePredefinedDNS(const QStringList &lines, QList<PredefinedDNSEntry> &out, QString *error) {
        QHash<QString, qsizetype> placeOf;
        for (const auto &line: lines) {
            const auto words = line.section(u'#', 0, 0).simplified().split(u' ', Qt::SkipEmptyParts);
            if (words.isEmpty()) continue;

            const auto refuse = [&] {
                if (error != nullptr) *error = line.trimmed();
                return false;
            };
            QHostAddress address;
            if (words.size() < 2 || !address.setAddress(words.first())) return refuse();
            address.setScopeId({});

            for (auto domain: words.sliced(1)) {
                domain = domain.toLower();
                while (domain.endsWith(u'.')) domain.chop(1);
                if (domain.isEmpty()) return refuse();

                const auto known = placeOf.constFind(domain);
                const auto place = known != placeOf.cend() ? *known : out.size();
                if (known == placeOf.cend()) {
                    placeOf.insert(domain, place);
                    out.append(PredefinedDNSEntry{domain, {}, {}});
                }
                auto &addresses = address.protocol() == QAbstractSocket::IPv6Protocol ? out[place].v6 : out[place].v4;
                if (const auto text = address.toString(); !addresses.contains(text)) addresses.append(text);
            }
        }
        return true;
    }

    bool IsValidDuration(const QString &text) {
        return Validation::Duration(text, {Validation::Empty::Required}).isEmpty();
    }
} // namespace Configs
