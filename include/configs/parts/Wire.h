// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

#include <climits>
#include <functional>
#include <initializer_list>
#include <optional>
#include <variant>
#include <vector>

#include "include/configs/parts/Part.h"

// What the server types have in common when they are read from links and saved profiles, and written to them and to the
// core's configuration. A type lists its plain settings in a Table; only what is special about it stays in its own code.
namespace Configs {
    class Server;
    class TLS;
    class Transport;
}

namespace Configs::Wire {
    // A share link that is being read.
    class LinkIn {
    public:
        explicit LinkIn(const QString &link);

        // As it was given. Some programs put base64 where an address belongs, of which QUrl keeps nothing or changes the case.
        [[nodiscard]] const QString &raw() const { return given; }

        [[nodiscard]] bool isValid() const { return address.isValid(); }
        // A port list such as 1000-2000 makes QUrl call the link invalid, though it has read the rest.
        [[nodiscard]] bool isReadable() const;

        [[nodiscard]] const QUrl &url() const { return address; }
        [[nodiscard]] const QUrlQuery &query() const { return items; }
        [[nodiscard]] QString scheme() const { return address.scheme(); }

        [[nodiscard]] bool has(const QString &key) const { return items.hasQueryItem(key); }
        [[nodiscard]] QString text(const QString &key) const { return items.queryItemValue(key, QUrl::FullyDecoded); }
        [[nodiscard]] bool isOn(const QString &key) const { return text(key) == QLatin1String("true"); }

        // "name:secret", which v2rayN writes as base64 in place of the name.
        [[nodiscard]] QPair<QString, QString> login() const;

    private:
        QString given;
        QUrl address;
        QUrlQuery items;
    };

    // A share link that is being written. Empty values are left out; the dial settings always come last.
    class LinkOut {
    public:
        LinkOut(const QString &scheme, const Server &server);

        void user(const QString &name, const QString &secret = {});
        void add(const QString &key, const QString &value);

        // For what is unusual about the address of a type.
        [[nodiscard]] QUrl &url() { return address; }
        // TLS, a transport and the like write themselves into it.
        [[nodiscard]] QUrlQuery &query() { return items; }
        [[nodiscard]] QString text();

    private:
        const Server &server;
        QUrl address;
        QUrlQuery items;
    };

    // The server's entry in the core's configuration. The first part that cannot be built decides the outcome.
    class CoreObject {
    public:
        CoreObject(const QString &type, const BuildResult &server);

        // As an object of its own, unless it is empty.
        void put(const QString &key, const BuildResult &part);
        // Beside the other settings.
        void merge(const BuildResult &part);
        // TLS and the transport depend on each other.
        void putStream(const TLS &tls, const Transport &transport);

        [[nodiscard]] QJsonObject &fields() { return object; }
        [[nodiscard]] BuildResult result() const;

    private:
        QJsonObject object;
        QString error;
    };

    // The start of a saved profile.
    QJsonObject Typed(const QString &type, const QJsonObject &server);

    // TLS, a transport and the like are objects of their own there.
    template <typename Part>
    void ReadPart(const QJsonObject &from, const QString &key, Part &part) {
        if (from.contains(key)) part.readSaved(from.value(key).toObject());
    }
    void WritePart(QJsonObject &into, const QString &key, const QJsonObject &part);

    // "tcp", "udp" or empty for both.
    QString NetworkFromJson(const QJsonValue &value);
    QString NetworkFromClash(const clash::Entry &entry);

    using Held = std::variant<bool, int, QString, QStringList, Choice>;

    // How one setting is spelled and checked, whichever server type it belongs to.
    struct Trait {
        enum class Place { Everywhere, JsonOnly, LinkOnly };

        QString key;
        QString linkKey;
        // Every spelling that is read, when there is more than one: the last of them that a link has counts.
        QStringList linkKeys;
        // What remarks call it: with the name of the part it belongs to.
        QString shown;
        Place place = Place::Everywhere;
        bool isDigitInLinks = false;
        // "yes", "On" and 1 are as good as "true" in links.
        bool isWordInLinks = false;

        // Puts a value into its usual spelling: saved and shared profiles may hold another one.
        std::function<QString(const QString &)> tidy;
        // For a saved value that is not always plain text.
        std::function<QString(const QJsonValue &)> take;
        // A list in a link: how the text under a key is taken apart and put together. By commas, unless said otherwise.
        std::function<QStringList(const QString &text, const QString &key)> split;
        std::function<QString(const QStringList &)> join;
        // A list of lines, which saved profiles and other programs may also hold as one text.
        bool isLines = false;
        // What the import makes of the items of such a list.
        std::function<QStringList(const QStringList &, const QString &field)> sift;
        // A domain name: shown as it was typed, saved in its ASCII form.
        bool isHost = false;

        // Import drops a value that breaks `may` and says so, a value that breaks `must` stays and fails the server.
        Validation::Rule may, must;
        int least = 0, most = INT_MAX;
        // Remarks do not repeat the value.
        bool isSecret = false;
    };

    std::optional<Held> FromJson(const Trait &trait, const Held &kind, const QJsonValue &value);
    // Whether import may use the text; says so when it may not.
    bool IsAccepted(const Trait &trait, const QString &shown, const QString &text);
    std::optional<Held> FromLink(const Trait &trait, const Held &kind, const LinkIn &link, const QString &key);
    void ToJson(const Trait &trait, const Held &value, QJsonObject &into);
    void ToLink(const Trait &trait, const Held &value, const QString &key, QUrlQuery &into);
    Held Tidied(const Trait &trait, const Held &value);
    void Check(const Trait &trait, const Held &value, Validation::Issues &into);

    // A field of the class C and what is known about it. A number is written only when it is above zero.
    template <typename C>
    class Setting {
    public:
        template <typename Value>
        Setting(const char *key, Value C::*field) : field(field) {
            trait.key = trait.linkKey = trait.shown = QString::fromLatin1(key);
        }

        Setting &inLinks(const char *key) { trait.linkKey = QString::fromLatin1(key); return *this; }
        Setting &readAs(const QStringList &keys) { trait.linkKeys = keys; return *this; }
        Setting &onlyInJson() { trait.place = Trait::Place::JsonOnly; return *this; }
        Setting &onlyInLinks() { trait.place = Trait::Place::LinkOnly; return *this; }
        Setting &asDigit() { trait.isDigitInLinks = true; return *this; }
        Setting &asWord() { trait.isWordInLinks = true; return *this; }
        Setting &listed(decltype(Trait::split) from, decltype(Trait::join) to = {}) { trait.split = std::move(from); trait.join = std::move(to); return *this; }
        Setting &lines() { trait.isLines = true; return *this; }
        Setting &sifted(decltype(Trait::sift) way) { trait.sift = std::move(way); return *this; }
        Setting &asHost() { trait.isHost = true; return *this; }
        Setting &tidied(std::function<QString(const QString &)> way) { trait.tidy = std::move(way); return *this; }
        Setting &trimmed() { return tidied([](const QString &text) { return text.trimmed(); }); }
        Setting &taken(std::function<QString(const QJsonValue &)> way) { trait.take = std::move(way); return *this; }
        Setting &may(Validation::Rule rule) { trait.may = std::move(rule); return *this; }
        Setting &must(Validation::Rule rule) { trait.must = std::move(rule); return *this; }
        Setting &within(int least, int most) { trait.least = least; trait.most = most; return *this; }
        Setting &secret() { trait.isSecret = true; return *this; }
        // Written only while this holds.
        Setting &when(bool (*holds)(const C &)) { condition = holds; return *this; }

        void nameWithin(const QString &part) { trait.shown = part + u'.' + trait.key; }
        [[nodiscard]] const Trait &about() const { return trait; }
        [[nodiscard]] bool isWritten(const C &object) const { return condition == nullptr || condition(object); }

        [[nodiscard]] Held of(const C &object) const {
            return std::visit([&object](auto member) { return Held(object.*member); }, field);
        }

        void put(C &object, const std::optional<Held> &value) const {
            if (!value) return;
            std::visit([&](auto member) { object.*member = std::get<std::decay_t<decltype(object.*member)>>(*value); }, field);
        }

    private:
        Trait trait;
        std::variant<bool C::*, int C::*, QString C::*, QStringList C::*, Choice C::*> field;
        bool (*condition)(const C &) = nullptr;
    };

    template <typename C>
    class Table {
    public:
        Table(std::initializer_list<Setting<C>> list) : settings(list) {}
        // The settings of a part: remarks about a saved profile name it as well.
        Table(const QString &part, std::initializer_list<Setting<C>> list) : settings(list) {
            for (auto &setting : settings) setting.nameWithin(part);
        }

        void read(C &into, const QJsonObject &from) const {
            for (const auto &setting : settings) {
                const auto &trait = setting.about();
                if (trait.place == Trait::Place::LinkOnly || !from.contains(trait.key)) continue;
                setting.put(into, FromJson(trait, setting.of(into), from.value(trait.key)));
            }
        }

        // The prefix stands before every key.
        void read(C &into, const LinkIn &from, const QString &prefix = {}) const {
            for (const auto &setting : settings) {
                const auto &trait = setting.about();
                if (trait.place == Trait::Place::JsonOnly) continue;
                for (const auto &key : trait.linkKeys.isEmpty() ? QStringList{trait.linkKey} : trait.linkKeys) {
                    if (from.has(prefix + key)) setting.put(into, FromLink(trait, setting.of(into), from, prefix + key));
                }
            }
        }

        // One text that came by another way, under the rules of the setting.
        void take(C &into, const QString &key, const QString &text, const QString &shown) const {
            for (const auto &setting : settings) {
                const auto &trait = setting.about();
                if (trait.key != key) continue;
                const auto usual = std::get<QString>(Tidied(trait, text));
                if (IsAccepted(trait, shown, usual)) setting.put(into, usual);
            }
        }

        void write(const C &from, QJsonObject &into) const {
            for (const auto &setting : settings) {
                if (setting.about().place != Trait::Place::LinkOnly && setting.isWritten(from)) ToJson(setting.about(), setting.of(from), into);
            }
        }

        void write(const C &from, QUrlQuery &into, const QString &prefix = {}) const {
            for (const auto &setting : settings) {
                const auto &trait = setting.about();
                if (trait.place != Trait::Place::JsonOnly && setting.isWritten(from)) ToLink(trait, setting.of(from), prefix + trait.linkKey, into);
            }
        }

        // The core reads the names that profiles are saved with, but only in their usual spelling.
        void build(const C &from, QJsonObject &into) const {
            for (const auto &setting : settings) {
                const auto &trait = setting.about();
                if (trait.place != Trait::Place::LinkOnly && setting.isWritten(from)) ToJson(trait, Tidied(trait, setting.of(from)), into);
            }
        }

        void check(const C &from, Validation::Issues &into) const {
            for (const auto &setting : settings) Check(setting.about(), setting.of(from), into);
        }

    private:
        std::vector<Setting<C>> settings;
    };
} // namespace Configs::Wire
