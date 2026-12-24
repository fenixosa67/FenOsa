// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/DnsTunnel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

// A dnst:// link is either dnst://domain/transport/backend?name=value#tag or a JSON object in base64.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        enum class DnstLayer { Transport, Backend };
        enum class DnstKind { Text, Number, Switch };

        struct DnstParam {
            const char *name;
            DnstLayer layer;
            DnstKind kind = DnstKind::Text;

            [[nodiscard]] QString key() const { return QString::fromLatin1(name).replace(u'-', u'_'); }
        };

        // In the order in which a link has them.
        constexpr DnstParam dnstParams[] = {
            {"pubkey", DnstLayer::Transport},
            {"cert", DnstLayer::Transport},
            {"record-type", DnstLayer::Transport},
            {"dnstt-compat", DnstLayer::Transport, DnstKind::Switch},
            {"clientid-size", DnstLayer::Transport, DnstKind::Number},
            {"idle-timeout", DnstLayer::Transport},
            {"keepalive", DnstLayer::Transport},
            {"mkey", DnstLayer::Transport},
            {"encryption", DnstLayer::Transport, DnstKind::Number},
            {"user", DnstLayer::Backend},
            {"password", DnstLayer::Backend},
            {"pk", DnstLayer::Backend},
            {"method", DnstLayer::Backend},
        };

        bool isDnstParam(const QString &name) {
            return std::any_of(std::begin(dnstParams), std::end(dnstParams), [&](const DnstParam &one) { return name == QLatin1String(one.name); });
        }

        QString textOfDnstValue(const QJsonValue &value) {
            if (value.isBool()) return value.toBool() ? u"true"_s : u"false"_s;
            if (!value.isDouble()) return value.toString();
            const double number = value.toDouble();
            const bool isWhole = std::abs(number) < 1e15 && number == std::trunc(number);
            return isWhole ? QString::number(static_cast<qint64>(number)) : QString::number(number);
        }

        QString formValue(QString text) {
            return PercentDecodeLenient(text.replace(u'+', u' '));
        }

        QString pathWord(const QStringList &path, qsizetype place) {
            return PercentDecodeLenient(path.value(place)).trimmed();
        }

        void readReadableDnst(const QString &path, const QString &query, DnstLink &into) {
            const auto words = path.split(u'/');
            into.domain = pathWord(words, 0);
            into.transport = pathWord(words, 1).toLower();
            into.backend = pathWord(words, 2).toLower();
            const auto pairs = query.split(u'&', Qt::SkipEmptyParts);
            for (const auto &pair : pairs) {
                const auto name = formValue(pair.section(u'=', 0, 0)).trimmed().toLower();
                if (isDnstParam(name)) into.params.insert(name, formValue(pair.section(u'=', 1)));
            }
        }

        // Gives the problem back.
        QString readPackedDnst(const QString &text, DnstLink &into) {
            const auto bytes = DnsTunnelBase64(text);
            if (bytes.isEmpty()) return ValidationText::tr("The link is damaged: its payload is not valid base64.");
            const auto document = QJsonDocument::fromJson(bytes);
            if (!document.isObject()) return ValidationText::tr("The link is damaged: its payload is not a JSON object.");
            const auto root = document.object();
            const auto transport = root["transport"_L1].toObject(), backend = root["backend"_L1].toObject();
            if (const auto tag = root["tag"_L1].toString().trimmed(); !tag.isEmpty()) into.tag = tag;
            into.domain = transport["domain"_L1].toString().trimmed();
            into.transport = transport["type"_L1].toString().trimmed().toLower();
            into.backend = backend["type"_L1].toString().trimmed().toLower();
            for (const auto &param : dnstParams) {
                const auto value = (param.layer == DnstLayer::Transport ? transport : backend).value(param.key());
                if (!value.isUndefined()) into.params.insert(QString::fromLatin1(param.name), textOfDnstValue(value));
            }
            // dnstm has the whole text of the SSH key under this name.
            if (!into.params.contains(u"pk"_s) && backend.contains("key"_L1)) into.params.insert(u"pk"_s, textOfDnstValue(backend["key"_L1]));
            into.hasResolvers = root.contains("resolvers"_L1);
            if (into.hasResolvers) into.resolvers = JsonStringList(root["resolvers"_L1], u"resolvers"_s);
            return {};
        }

        QString readDnst(const QString &link, DnstLink &into) {
            into = {};
            if (link.size() > 64 * 1024) return ValidationText::tr("The link is too long.");
            if (!link.startsWith("dnst://"_L1, Qt::CaseInsensitive)) return ValidationText::tr("Not a dnst:// link.");
            const auto text = link.sliced(7).trimmed();
            const auto body = text.section(u'#', 0, 0), path = body.section(u'?', 0, 0);
            into.tag = PercentDecodeLenient(text.section(u'#', 1)).trimmed();
            if (path.contains(u'/')) {
                readReadableDnst(path, body.section(u'?', 1), into);
            } else if (const auto problem = readPackedDnst(path, into); !problem.isEmpty()) {
                into = {};
                return problem;
            }
            return into.transport.isEmpty() ? ValidationText::tr("The link does not name the tunnel type.") : QString();
        }

        void unpackDnstKey(DnstLink &link) {
            const auto key = link.params.value(u"pk"_s).trimmed();
            if (key.isEmpty()) return;
            const auto pem = key.contains("-----BEGIN "_L1) ? key : DnstPrivateKeyPem(key);
            if (!pem.isEmpty()) {
                link.params.insert(u"pk"_s, pem);
                return;
            }
            ParseDiag::Warn(u"ssh_private_key"_s, ValidationText::tr("The SSH private key in the link could not be read; it was ignored."));
            link.params.remove(u"pk"_s);
        }

        QJsonValue jsonOfDnstValue(const DnstParam &param, const QString &value) {
            if (param.kind == DnstKind::Switch) return value == "true"_L1;
            if (param.kind == DnstKind::Number) return value.toInt();
            return value;
        }

        QString packedDnst(const DnstLink &link) {
            QJsonObject transport{{u"type"_s, link.transport}, {u"domain"_s, link.domain}}, backend{{u"type"_s, link.backend}};
            for (const auto &param : dnstParams) {
                const auto value = link.params.value(QString::fromLatin1(param.name));
                if (!value.isEmpty()) (param.layer == DnstLayer::Transport ? transport : backend).insert(param.key(), jsonOfDnstValue(param, value));
            }
            QJsonObject root{{u"transport"_s, transport}, {u"backend"_s, backend}};
            if (!link.tag.isEmpty()) root.insert("tag"_L1, link.tag);
            const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
            return "dnst://"_L1 + QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        }

        QString escapedDnst(const QString &text) {
            return QString::fromLatin1(QUrl::toPercentEncoding(text));
        }

        // Types of private keys in the order of their fields: numbers, bytes, lists. The first field of an "EC" key is the number 1.
        struct AsnField {
            char tag;
            QByteArray content;
        };
        constexpr char asnNumber = 0x02, asnBytes = 0x04, asnList = 0x30;

        // Takes the first field off the data.
        std::optional<AsnField> takeAsnField(QByteArray &data) {
            const auto at = [&data](qsizetype place) { return static_cast<quint8>(data[place]); };
            if (data.size() < 2) return {};
            quint64 size = at(1);
            qsizetype start = 2;
            if (size > 0x7F) {
                // Not the size, but how many bytes it takes.
                start += static_cast<qsizetype>(size & 0x7F);
                if (start == 2 || start > 6 || start > data.size()) return {};
                size = 0;
                for (qsizetype i = 2; i < start; ++i) size = size << 8 | at(i);
            }
            if (size > static_cast<quint64>(data.size() - start)) return {};
            const AsnField field{data[0], data.sliced(start, static_cast<qsizetype>(size))};
            data = data.sliced(start + static_cast<qsizetype>(size));
            return field;
        }

        QString privateKeyType(QByteArray key) {
            if (key.startsWith(QByteArray("openssh-key-v1\0", 15))) return u"OPENSSH PRIVATE KEY"_s;
            const auto whole = takeAsnField(key);
            if (!whole || whole->tag != asnList || !key.isEmpty()) return {};
            QByteArray tags, first;
            for (auto rest = whole->content; !rest.isEmpty() && tags.size() <= 16;) {
                const auto field = takeAsnField(rest);
                if (!field) return {};
                if (tags.isEmpty()) first = field->content;
                tags += field->tag;
            }
            const auto numbers = std::find_if(tags.begin(), tags.end(), [](char tag) { return tag != asnNumber; }) - tags.begin();
            if (tags.startsWith(QByteArray{"\x02\x30\x04"})) return u"PRIVATE KEY"_s;
            if (tags == "\x30\x04") return u"ENCRYPTED PRIVATE KEY"_s;
            if (tags.startsWith("\x02\x04") && first == "\x01") return u"EC PRIVATE KEY"_s;
            if (numbers == 6 && tags.size() == 6) return u"DSA PRIVATE KEY"_s;
            return numbers >= 9 ? u"RSA PRIVATE KEY"_s : QString();
        }
    }

    bool DecodeDnstLink(const QString &link, DnstLink &out, QString *error) {
        const auto problem = readDnst(link, out);
        if (error != nullptr && !problem.isEmpty()) *error = problem;
        if (problem.isEmpty()) unpackDnstKey(out);
        return problem.isEmpty();
    }

    QString DnstLinkTransport(const QString &link) {
        const ParseDiag::Scope unheard;
        DnstLink parsed;
        return readDnst(link, parsed).isEmpty() ? parsed.transport : QString();
    }

    QString EncodeDnstLink(const DnstLink &link, bool asJson) {
        if (asJson) return packedDnst(link);
        QStringList pairs;
        for (const auto &param : dnstParams) {
            const auto name = QString::fromLatin1(param.name);
            const auto value = name == "pk"_L1 ? DnstPrivateKeyParam(link.params.value(name)) : link.params.value(name);
            if (!value.isEmpty()) pairs << name + u'=' + escapedDnst(value);
        }
        auto text = "dnst://"_L1 + link.domain + u'/' + link.transport + u'/' + link.backend;
        if (!pairs.isEmpty()) text += u'?' + pairs.join(u'&');
        if (!link.tag.isEmpty()) text += u'#' + escapedDnst(link.tag);
        return text;
    }

    QByteArray DnsTunnelBase64(const QString &text) {
        // A form turns the plus into a space.
        auto letters = QString(text).remove(u'\r').remove(u'\n').remove(u'\t').replace(u' ', u'-').replace(u'+', u'-').replace(u'/', u'_');
        while (letters.endsWith(u'=')) letters.chop(1);
        // Letters outside Latin-1 must not turn into others.
        const auto wrong = std::any_of(letters.begin(), letters.end(), [](QChar c) { return c.unicode() >= 128; });
        if (letters.isEmpty() || wrong) return {};
        const auto padding = QByteArray((4 - letters.size() % 4) % 4, '=');
        return QByteArray::fromBase64Encoding(letters.toLatin1() + padding, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors).decoded;
    }

    QString DnstPrivateKeyPem(const QString &param) {
        const auto key = DnsTunnelBase64(param.trimmed());
        const auto type = privateKeyType(key);
        if (type.isEmpty()) return {};
        const auto text = QString::fromLatin1(key.toBase64());
        QStringList lines{"-----BEGIN "_L1 + type + "-----"_L1};
        for (qsizetype i = 0; i < text.size(); i += 64) lines << text.mid(i, 64);
        lines << "-----END "_L1 + type + "-----"_L1;
        return lines.join(u'\n');
    }

    QString DnstPrivateKeyParam(const QString &pem) {
        const auto begin = pem.indexOf("-----BEGIN "_L1);
        const auto start = begin < 0 ? -1 : pem.indexOf("-----"_L1, begin + 11);
        const auto end = start < 0 ? -1 : pem.indexOf("-----END "_L1, start + 5);
        if (end < 0) return {};
        const auto body = pem.sliced(start + 5, end - start - 5).removeIf([](QChar c) { return c.isSpace(); });
        if (body.contains(u':')) return {};
        const auto key = QByteArray::fromBase64Encoding(body.toUtf8(), QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
        if (!key) return {};
        return QString::fromLatin1(key.decoded.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }
}
