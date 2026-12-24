// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Wire.h"

#include <QJsonArray>

#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/parts/Server.h"
#include "include/configs/parts/Tls.h"
#include "include/configs/parts/Transport.h"
#include "include/configs/common/utils.h"

namespace Configs::Wire {
    using namespace Qt::StringLiterals;

    LinkIn::LinkIn(const QString &link) : given(link), address(link), items(address.query()) {}

    bool LinkIn::isReadable() const {
        return isValid() || address.errorString().startsWith("Invalid port"_L1);
    }

    QPair<QString, QString> LinkIn::login() const {
        const auto name = address.userName(), secret = address.password();
        if (!secret.isEmpty() || name.isEmpty()) return {name, secret};
        // Many a plain name is valid base64 as well, so only a decoded pair counts.
        const auto decoded = QString::fromUtf8(DecodeB64IfValid(name));
        const auto colon = decoded.indexOf(u':');
        return colon < 0 ? QPair(name, secret) : QPair(decoded.left(colon), decoded.mid(colon + 1));
    }

    LinkOut::LinkOut(const QString &scheme, const Server &server) : server(server) {
        address.setScheme(scheme);
        address.setHost(server.server);
        address.setPort(server.server_port);
        if (!server.name.isEmpty()) address.setFragment(server.name, QUrl::DecodedMode);
    }

    void LinkOut::user(const QString &name, const QString &secret) {
        if (!name.isEmpty()) address.setUserName(name);
        if (!secret.isEmpty()) address.setPassword(secret);
    }

    void LinkOut::add(const QString &key, const QString &value) {
        if (!value.isEmpty()) items.addQueryItem(key, queryText(value));
    }

    QString LinkOut::text() {
        server.dial.writeLink(items);
        if (!items.isEmpty()) address.setQuery(items);
        // Without a port that the server cannot have, the link would silently lead to another one.
        if (server.server_port > 65535) return {};
        return address.toString(QUrl::FullyEncoded);
    }

    CoreObject::CoreObject(const QString &type, const BuildResult &server) : object(Typed(type, server.object)), error(server.error) {}

    void CoreObject::put(const QString &key, const BuildResult &part) {
        if (error.isEmpty()) error = part.error;
        WritePart(object, key, part.object);
    }

    void CoreObject::merge(const BuildResult &part) {
        if (error.isEmpty()) error = part.error;
        mergeJsonObjects(object, part.object);
    }

    void CoreObject::putStream(const TLS &tls, const Transport &transport) {
        const auto security = tls.build();
        const auto carrier = transport.build();
        put(u"tls"_s, {TlsForTransport(security.object, transport.type), security.error});
        put(u"transport"_s, {TransportForTls(carrier.object, security.object), carrier.error});
    }

    BuildResult CoreObject::result() const {
        return error.isEmpty() ? BuildResult{object, {}} : BuildResult{{}, error};
    }

    QJsonObject Typed(const QString &type, const QJsonObject &server) {
        auto object = server;
        object.insert("type"_L1, type);
        return object;
    }

    void WritePart(QJsonObject &into, const QString &key, const QJsonObject &part) {
        if (!part.isEmpty()) into.insert(key, part);
    }

    QString NetworkFromJson(const QJsonValue &value) {
        // Without a listener this is a saved profile, which keeps what it holds.
        return ParseDiag::Active() ? ImportOutboundNetwork(value) : value.toString();
    }

    QString NetworkFromClash(const clash::Entry &entry) {
        // Clash leaves UDP off unless told otherwise, so only a written "udp: false" means something.
        return entry.has_udp && !entry.udp ? u"tcp"_s : QString();
    }

    namespace {
        template <typename Value>
        constexpr bool isText = std::is_same_v<Value, QString>;
        template <typename Value>
        constexpr bool isNumber = std::is_same_v<Value, int>;
        template <typename Value>
        constexpr bool isSwitch = std::is_same_v<Value, bool>;
        template <typename Value>
        constexpr bool isChoice = std::is_same_v<Value, Choice>;

        QString usualSpelling(const Trait &trait, const QString &text) {
            return trait.tidy ? trait.tidy(text) : text;
        }

        bool isYes(const Trait &trait, const QString &text) {
            if (text == "true"_L1 || (trait.isDigitInLinks && text.toInt() > 0)) return true;
            static const QStringList words{u"1"_s, u"true"_s, u"yes"_s, u"on"_s};
            return trait.isWordInLinks && words.contains(text.trimmed().toLower());
        }
    }

    bool IsAccepted(const Trait &trait, const QString &shown, const QString &text) {
        return !trait.may || AcceptOptional(shown, trait.may(text), trait.isSecret ? QString() : text);
    }

    std::optional<Held> FromJson(const Trait &trait, const Held &kind, const QJsonValue &value) {
        // Without a listener this is a saved profile, which keeps what it holds.
        const bool isImport = ParseDiag::Active();
        return std::visit([&]<typename Value>(const Value &) -> std::optional<Held> {
            if constexpr (isSwitch<Value>) {
                return value.toBool();
            } else if constexpr (isChoice<Value>) {
                return Choice(value.toBool());
            } else if constexpr (isNumber<Value>) {
                const int number = value.toInt();
                return isImport && !IsAccepted(trait, trait.shown, QString::number(number)) ? std::nullopt : std::optional<Held>(number);
            } else if constexpr (isText<Value>) {
                const auto text = usualSpelling(trait, trait.take ? trait.take(value) : value.toString());
                return isImport && !IsAccepted(trait, trait.shown, text) ? std::nullopt : std::optional<Held>(text);
            } else {
                auto items = JsonStringList(value, trait.shown);
                if (trait.isLines) items = items.join(u'\n').split(u'\n', Qt::SkipEmptyParts);
                return isImport && trait.sift ? trait.sift(items, trait.shown) : items;
            }
        }, kind);
    }

    std::optional<Held> FromLink(const Trait &trait, const Held &kind, const LinkIn &link, const QString &key) {
        const auto raw = link.text(key);
        return std::visit([&]<typename Value>(const Value &) -> std::optional<Held> {
            if constexpr (isSwitch<Value>) {
                return isYes(trait, raw);
            } else if constexpr (isChoice<Value>) {
                return Choice(isYes(trait, raw));
            } else if constexpr (isNumber<Value>) {
                const auto text = raw.trimmed();
                if (!IsAccepted(trait, key, text) || !AcceptOptional(key, Validation::Int(text, trait.least, trait.most), text)) return {};
                const auto number = Validation::ToInt(text);
                return number ? std::optional<Held>(static_cast<int>(*number)) : std::nullopt;
            } else if constexpr (isText<Value>) {
                const auto text = usualSpelling(trait, raw);
                return IsAccepted(trait, key, text) ? std::optional<Held>(text) : std::nullopt;
            } else {
                return trait.split ? trait.split(raw, key) : raw.split(u',', Qt::SkipEmptyParts);
            }
        }, kind);
    }

    void ToJson(const Trait &trait, const Held &value, QJsonObject &into) {
        std::visit([&]<typename Value>(const Value &held) {
            if constexpr (isSwitch<Value>) {
                if (held) into.insert(trait.key, true);
            } else if constexpr (isChoice<Value>) {
                if (held) into.insert(trait.key, *held);
            } else if constexpr (isNumber<Value>) {
                if (held > 0) into.insert(trait.key, held);
            } else if constexpr (isText<Value>) {
                if (!held.isEmpty()) into.insert(trait.key, trait.isHost ? toAceHost(held) : held);
            } else {
                if (!held.isEmpty()) into.insert(trait.key, QJsonArray::fromStringList(held));
            }
        }, value);
    }

    void ToLink(const Trait &trait, const Held &value, const QString &key, QUrlQuery &into) {
        const auto text = std::visit([&]<typename Value>(const Value &held) -> QString {
            if constexpr (isSwitch<Value>) return !held ? QString() : trait.isDigitInLinks ? u"1"_s : u"true"_s;
            else if constexpr (isChoice<Value>) return !held ? QString() : *held ? u"true"_s : u"false"_s;
            else if constexpr (isNumber<Value>) return held > 0 ? QString::number(held) : QString();
            else if constexpr (isText<Value>) return held;
            else return trait.join ? trait.join(held) : held.join(u',');
        }, value);
        if (!text.isEmpty()) into.addQueryItem(key, queryText(text));
    }

    Held Tidied(const Trait &trait, const Held &value) {
        const auto text = std::get_if<QString>(&value);
        return text ? Held(usualSpelling(trait, *text)) : value;
    }

    void Check(const Trait &trait, const Held &value, Validation::Issues &into) {
        const auto report = [&](const QString &text) {
            for (const auto &rule : {trait.must, trait.may}) {
                const auto message = rule ? rule(usualSpelling(trait, text)) : QString();
                if (!message.isEmpty()) into.append({Validation::Severity::Error, trait.shown, message, trait.isSecret ? QString() : text});
            }
        };
        if (const auto text = std::get_if<QString>(&value)) report(*text);
        if (const auto number = std::get_if<int>(&value)) report(QString::number(*number));
    }
} // namespace Configs::Wire
