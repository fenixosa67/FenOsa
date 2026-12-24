// FenOsa · 2026-12-23 · GPL-3.0
#include <QJsonDocument>
#include <QRegularExpression>

#include "include/configs/ParseDiagnostics.h"
#include "include/base/Json.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/FlatToml.h"
#include "include/configs/outbounds/masterdns.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        bool refuseMasterDns(const QString &field, const QString &message, const QString &value = {}) {
            ParseDiag::Error(field, message, value);
            return false;
        }

        // What is behind the "#" becomes the name, the rest stays.
        QString cutName(QString &text) {
            const auto mark = text.indexOf(u'#');
            if (mark < 0) return {};
            const auto name = PercentDecodeLenient(text.sliced(mark + 1)).trimmed();
            text.truncate(mark);
            return name;
        }

        QStringList listedInText(const QString &text) {
            static const QRegularExpression between(u"[,;\\s]+"_s);
            return text.split(between, Qt::SkipEmptyParts);
        }

        QByteArray unpackedMasterDns(const QString &text) {
            const auto bytes = DnsTunnelBase64(text.trimmed());
            if (bytes.isEmpty()) refuseMasterDns(u"link"_s, ValidationText::tr("The link is damaged: its payload is not valid base64."));
            return bytes;
        }

        void readCount(const QString &field, const QString &text, int least, int most, int &into) {
            const auto number = text.trimmed();
            if (!number.isEmpty() && AcceptOptional(field, Validation::Int(number, least, most), number)) into = number.toInt();
        }

        // A name by its place in the list.
        void readChoice(const QString &field, const QString &text, const QStringList &names, QString &into) {
            int place = -1;
            readCount(field, text, 0, static_cast<int>(names.size()) - 1, place);
            if (place >= 0) into = names.at(place);
        }

        void readSwitch(const QString &field, const QJsonValue &value, bool &into) {
            const auto problem = value.isBool() ? QString() : ValidationText::tr("Use true or false.");
            if (AcceptOptional(field, problem, value.toVariant().toString().left(32))) into = value.toBool();
        }

        QString tomlText(const QJsonValue &value) {
            return value.isDouble() ? QString::number(value.toDouble(), 'g', 15) : value.toVariant().toString();
        }

        // About the computer that the client ran on.
        bool isClientsOwn(const QString &key) {
            static const QRegularExpression names(u"^(?:LOG_LEVEL|MTU_USING_SECTION_SEPARATOR_TEXT|MTU_SERVERS_FILE_NAME|FD_CONTROL_UNIX_SOCKET|RESOLVERS_FILE_PATH"
                                                  "|(?:LISTEN|SOCKS5|LOCAL_DNS|SAVE_MTU)_.*|MTU_.*_FORMAT)$"_s);
            return names.match(key).hasMatch();
        }

        struct ClientCount {
            QString field;
            int least, most;
            int masterdns::*into;
        };

        const QHash<QString, ClientCount> &clientCounts() {
            static const QHash<QString, ClientCount> counts{
                {u"PACKET_DUPLICATION_COUNT"_s, {u"packet_duplication"_s, 1, 10, &masterdns::packet_duplication}},
                {u"SETUP_PACKET_DUPLICATION_COUNT"_s, {u"setup_packet_duplication"_s, 1, 12, &masterdns::setup_packet_duplication}},
                {u"MIN_UPLOAD_MTU"_s, {u"mtu_min_upload"_s, 0, 65535, &masterdns::mtu_min_upload}},
                {u"MAX_UPLOAD_MTU"_s, {u"mtu_max_upload"_s, 0, 65535, &masterdns::mtu_max_upload}},
                {u"MIN_DOWNLOAD_MTU"_s, {u"mtu_min_download"_s, 0, 65535, &masterdns::mtu_min_download}},
                {u"MAX_DOWNLOAD_MTU"_s, {u"mtu_max_download"_s, 0, 65535, &masterdns::mtu_max_download}},
                {u"MTU_TEST_RETRIES"_s, {u"mtu_test_retries"_s, 0, 1000, &masterdns::mtu_test_retries}},
                {u"MTU_TEST_PARALLELISM"_s, {u"mtu_test_parallelism"_s, 1, 4096, &masterdns::mtu_test_parallelism}},
            };
            return counts;
        }

        struct ClientChoice {
            QString field;
            QStringList names;
            QString masterdns::*into;
        };

        const QHash<QString, ClientChoice> &clientChoices() {
            static const QHash<QString, ClientChoice> choices{
                {u"UPLOAD_COMPRESSION_TYPE"_s, {u"upload_compression"_s, masterDnsCompressions, &masterdns::upload_compression}},
                {u"DOWNLOAD_COMPRESSION_TYPE"_s, {u"download_compression"_s, masterDnsCompressions, &masterdns::download_compression}},
                {u"RESOLVER_BALANCING_STRATEGY"_s, {u"balancing_strategy"_s, masterDnsStrategies, &masterdns::balancing_strategy}},
            };
            return choices;
        }

        void readTestTimeout(const QString &text, QString &into) {
            const double seconds = text.toDouble();
            const auto problem = seconds > 0 && seconds < 86400 ? QString() : ValidationText::tr("Use a number of seconds above 0.");
            if (AcceptOptional(u"mtu_test_timeout"_s, problem, text.left(32))) into = QString::number(seconds, 'g', 15) + u's';
        }
    }

    bool masterdns::readLink(const Wire::LinkIn &from) {
        const auto &link = from.raw();
        if (isTooLong(link)) return false;
        const auto start = link.indexOf("://"_L1);
        if (start < 0) return false;
        if (link.first(start).compare("dnst"_L1, Qt::CaseInsensitive) == 0) return readDnst(link);
        const auto text = link.sliced(start + 3).trimmed();
        if (text.startsWith("v1/"_L1, Qt::CaseInsensitive)) return readConfigLink(text.sliced(3));
        static const QRegularExpression withQuery(u"^v1(?=$|[?#])"_s, QRegularExpression::CaseInsensitiveOption);
        return withQuery.match(text).hasMatch() ? readQueryLink(text.sliced(2)) : readProfileLink(text);
    }

    // By its number. Without one it is what MasterDnsVPN takes itself.
    bool masterdns::readMethod(const QString &number) {
        const auto place = number.trimmed().isEmpty() ? masterDnsMethods.indexOf("xor"_L1) : Validation::ToInt(number.trimmed()).value_or(-1);
        if (place < 0 || place >= masterDnsMethods.size()) {
            return refuseMasterDns(u"encryption_method"_s, ValidationText::tr("Unknown encryption method: use a number from 0 to 5."), number.trimmed().left(16));
        }
        encryption_method = masterDnsMethods.at(place);
        return true;
    }

    bool masterdns::readDnst(const QString &link) {
        const auto opened = openDnst(link);
        if (!opened) return false;
        const auto field = u"mode"_s;
        if (opened->transport != "masterdns"_L1) return refuseMasterDns(field, ValidationText::tr("This DNS tunnel type is not supported."), opened->transport);
        name = opened->tag;
        domains = MasterDnsDomains({opened->domain});
        encryption_key = opened->params.value(u"mkey"_s);
        if (!readMethod(opened->params.value(u"encryption"_s))) return false;
        if (opened->backend.isEmpty()) return refuseMasterDns(field, ValidationText::tr("The link does not name the service behind the tunnel."));
        if (opened->backend != "socks"_L1 && opened->backend != "custom"_L1) {
            return refuseMasterDns(field, ValidationText::tr("MasterDNS only carries a SOCKS or a custom service."), opened->backend);
        }
        // A login there is for the listener of another client, not for the server.
        mode = opened->backend == "socks"_L1 ? u"socks5"_s : u"tcp"_s;
        if (opened->hasResolvers) takeResolvers(opened->resolvers, ResolverFlavor::MasterDns);
        return true;
    }

    // yptun: "v1?domains=…&key=…&enc=…&resolvers=…&bal=…&dup=…&proxy=…#name".
    bool masterdns::readQueryLink(QString text) {
        name = cutName(text);
        if (text.startsWith(u'?')) text.remove(0, 1);
        QHash<QString, QString> given;
        for (const auto &item : text.split(u'&', Qt::SkipEmptyParts)) {
            const auto key = PercentDecodeLenient(item.section(u'=', 0, 0)).trimmed().toLower();
            // The first one counts.
            if (!given.contains(key)) given.insert(key, PercentDecodeLenient(item.section(u'=', 1)));
        }
        domains = MasterDnsDomains(listedInText(given.value(u"domains"_s)));
        encryption_key = given.value(u"key"_s);
        if (!readMethod(given.value(u"enc"_s))) return false;
        if (given.contains(u"resolvers"_s)) takeResolvers(listedInText(given.value(u"resolvers"_s)), ResolverFlavor::MasterDns);
        // Here 0 leaves it to the client.
        auto strategies = masterDnsStrategies;
        strategies[0].clear();
        readChoice(u"balancing_strategy"_s, given.value(u"bal"_s), strategies, balancing_strategy);
        readCount(u"packet_duplication"_s, given.value(u"dup"_s), 0, 10, packet_duplication);
        if (!given.value(u"proxy"_s).trimmed().isEmpty()) {
            ParseDiag::Warn(u"link"_s,
                            ValidationText::tr("The link also carries a proxy to run over the tunnel; import that proxy separately and chain it over this profile."));
        }
        return true;
    }

    // WhiteDNS and Hidden-Node: a profile as JSON in base64.
    bool masterdns::readProfileLink(const QString &text) {
        static const QRegularExpression end(u"[#?]"_s);
        const auto bytes = unpackedMasterDns(text.section(end, 0, 0));
        if (bytes.isEmpty()) return false;
        const auto document = QJsonDocument::fromJson(bytes);
        const auto field = u"link"_s;
        if (!document.isObject()) return refuseMasterDns(field, ValidationText::tr("The link is damaged: its payload is not a JSON object."));

        static const QStringList schemas{u"whitedns.profile"_s, u"masterdns.profile"_s, u"stormdns.profile"_s};
        const auto schema = LowerName(document["schema"_L1].toString()), version = document["version"_L1].toVariant().toString().trimmed();
        if (!schemas.contains(schema)) return refuseMasterDns(field, ValidationText::tr("This MasterDNS link format is not supported."), schema.left(64));
        if (version != "1"_L1) return refuseMasterDns(field, ValidationText::tr("This MasterDNS link version is not supported."), version.left(16));

        const auto profile = document["profile"_L1].toObject(), shared = profile.value("server"_L1).toObject();
        // The programs spell the names differently.
        const auto either = [&shared](QLatin1StringView name, QLatin1StringView other) { return shared.value(shared.contains(name) ? name : other); };
        name = profile.value("name"_L1).toString().trimmed();
        domains = MasterDnsDomains(QStringList{shared.value("domain"_L1).toString()} + JsonStringList(shared.value("domains"_L1), u"domain"_s));
        encryption_key = either("encryption_key"_L1, "encryptionKey"_L1).toString();
        const auto method = either("encryption_method"_L1, "encryptionMethod"_L1);
        return readMethod(method.isDouble() ? QString::number(method.toDouble()) : method.toString());
    }

    // lucx-ui: the configuration of the client itself, which has no resolvers in it.
    bool masterdns::readConfigLink(const QString &text) {
        auto packed = text;
        name = cutName(packed);
        const auto bytes = unpackedMasterDns(packed);
        if (bytes.isEmpty()) return false;
        const auto entries = ReadFlatToml(QString::fromUtf8(bytes));
        if (!entries) return refuseMasterDns(u"link"_s, ValidationText::tr("The link is damaged: its client configuration cannot be read."));
        QStringList unknown;
        for (const auto &[key, value] : *entries) {
            if (!readClientSetting(key, value, unknown)) return false;
        }
        if (!unknown.isEmpty()) {
            ParseDiag::Warn(u"link"_s, ValidationText::tr("Settings this profile does not support were ignored."), unknown.join(", "_L1).left(256));
        }
        return true;
    }

    bool masterdns::readClientSetting(const QString &key, const QJsonValue &value, QStringList &unknown) {
        const auto usual = key.toUpper(), text = tomlText(value).trimmed();
        if (const auto count = clientCounts().constFind(usual); count != clientCounts().constEnd()) {
            readCount(count->field, text, count->least, count->most, this->*count->into);
        } else if (const auto choice = clientChoices().constFind(usual); choice != clientChoices().constEnd()) {
            readChoice(choice->field, text, choice->names, this->*choice->into);
        } else if (usual == "DOMAINS"_L1) {
            domains = MasterDnsDomains(value.isArray() ? QJsonArray2QListString(value.toArray()) : listedInText(text));
        } else if (usual == "ENCRYPTION_KEY"_L1) {
            encryption_key = tomlText(value);
        } else if (usual == "DATA_ENCRYPTION_METHOD"_L1) {
            return readMethod(text);
        } else if (usual == "PROTOCOL_TYPE"_L1) {
            mode = text.toLower();
            const bool isKnown = mode == "socks5"_L1 || mode == "tcp"_L1;
            return isKnown || refuseMasterDns(u"mode"_s, ValidationText::tr("Unknown protocol type: use SOCKS5 or TCP."), text.left(32));
        } else if (usual == "BASE_ENCODE_DATA"_L1) {
            readSwitch(u"base64_response"_s, value, base64_response);
        } else if (usual == "AUTO_REMOVE_LOW_MTU_SERVERS"_L1) {
            readSwitch(u"mtu_auto_remove_low"_s, value, mtu_auto_remove_low);
        } else if (usual == "MTU_TEST_TIMEOUT"_L1) {
            readTestTimeout(text, mtu_test_timeout);
        } else if (!isClientsOwn(usual)) {
            unknown << key.left(64);
        }
        return true;
    }
} // namespace Configs
