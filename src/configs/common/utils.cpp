// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/utils.h"

#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

#include "include/configs/ParseDiagnostics.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    bool AcceptOptional(const QString &field, const QString &message, const QString &value) {
        if (!message.isEmpty()) ParseDiag::Warn(field, ValidationText::tr("%1 The value was ignored.").arg(message), value);
        return message.isEmpty();
    }

    void ReadQueryInt(const QUrlQuery &query, const QString &key, int &target, int min, int max) {
        if (!query.hasQueryItem(key)) return;
        const auto text = query.queryItemValue(key, QUrl::FullyDecoded).trimmed();
        if (AcceptOptional(key, Validation::Int(text, min, max), text)) target = static_cast<int>(Validation::ToInt(text).value_or(target));
    }

    QStringList JsonStringList(const QJsonValue &value, const QString &field) {
        if (value.isNull() || value.isUndefined()) return {};
        if (const auto text = value.toString(); value.isString()) return text.isEmpty() ? QStringList() : QStringList{text};
        if (!value.isArray()) {
            ParseDiag::Warn(field, ValidationText::tr("Expected text or a list of text, so the value was ignored."));
            return {};
        }
        const auto items = value.toArray();
        QStringList texts;
        for (const auto &item : items) {
            if (item.isString()) texts << item.toString();
        }
        if (texts.size() < items.size()) ParseDiag::Warn(field, ValidationText::tr("List items that are not text were ignored."));
        return texts;
    }

    QString LegacyComboValue(const QString &value, const QStringList &identifiers) {
        // The other labels only differ in spaces and capital letters.
        static const QHash<QString, QString> translations{
            {u"нативный"_s, u"native"_s},         {u"bbr v2"_s, u"bbr2"_s},           {u"вариант bbr"_s, u"bbr_variant"_s},
            {u"bbr变体"_s, u"bbr_variant"_s},     {u"标准bbr"_s, u"bbr_standard"_s},
        };
        const auto label = value.trimmed().toLower();
        const QStringList readings{translations.value(label, label), QString(label).replace(u' ', u'_'), QString(label).remove(u' ')};
        const auto fit = std::find_if(readings.begin(), readings.end(), [&](const QString &reading) { return identifiers.contains(reading); });
        return fit == readings.end() ? value.trimmed() : *fit;
    }

    // Quoted text counts even when it is empty, bare text ends at a space or an equals sign.
    QStringList parseHeaderPairs(const QString &rawHeader) {
        QStringList texts;
        QString text;
        bool isQuoted = false;
        const auto finish = [&](bool isKeptEmpty) {
            if (isKeptEmpty || !text.isEmpty()) texts << text;
            text.clear();
        };
        for (const auto letter : rawHeader) {
            if (letter == u'"') {
                if (isQuoted) finish(true);
                isQuoted = !isQuoted;
            } else if (!isQuoted && (letter == u' ' || letter == u'=')) {
                finish(false);
            } else {
                text += letter;
            }
        }
        finish(false);
        return texts.size() % 2 == 0 ? texts : QStringList();
    }

    QStringList jsonObjectToQStringList(const QJsonObject &obj) {
        QStringList list;
        for (auto item = obj.begin(); item != obj.end(); ++item) list << item.key() << item.value().toString();
        return list;
    }

    QJsonObject qStringListToJsonObject(const QStringList &list) {
        QJsonObject object;
        if (list.size() % 2 != 0) return object;
        for (qsizetype i = 0; i < list.size(); i += 2) object.insert(list[i], list[i + 1]);
        return object;
    }

    void mergeJsonObjects(QJsonObject &baseObject, const QJsonObject &obj) {
        for (auto item = obj.begin(); item != obj.end(); ++item) baseObject.insert(item.key(), item.value());
    }

    namespace Checks {
        QString HostHeader(const QString &text, bool allowList) {
            const auto check = Validation::Rules::HostPort(false);
            if (allowList) return Validation::EachItem(text, Validation::Split::Comma, check);
            return text.trimmed().isEmpty() ? QString() : check(text);
        }

        QString ServerName(const QString &text) {
            const auto problem = Validation::Host(text, Validation::Empty::Allowed);
            const bool isOnlyThePort = !problem.isEmpty() && Validation::HostPort(text, true).isEmpty();
            return isOnlyThePort ? ValidationText::tr("Enter only the domain name, without a port.") : problem;
        }
    }

    QString toAceHost(const QString &host) {
        // Xray's raw header and the http transport have a list of hosts.
        if (host.contains(u',')) {
            auto names = host.split(u',');
            for (auto &name : names) name = toAceHost(name.trimmed());
            return names.join(u',');
        }
        if (std::all_of(host.begin(), host.end(), [](QChar letter) { return letter.unicode() < 128; })) return host;
        // Empty for an address and for a name that breaks the rules.
        const auto ace = QUrl::toAce(host);
        return ace.isEmpty() ? host : QString::fromLatin1(ace);
    }

    namespace {
        bool isPrivateAddress(QHostAddress address) {
            static const auto ranges = [] {
                QList<QPair<QHostAddress, int>> list;
                for (const auto *range : {"0.0.0.0/8", "10.0.0.0/8", "100.64.0.0/10", "127.0.0.0/8", "169.254.0.0/16", "172.16.0.0/12",
                                          "192.0.0.0/24", "192.0.2.0/24", "192.88.99.0/24", "192.168.0.0/16", "198.18.0.0/15", "198.51.100.0/24",
                                          "203.0.113.0/24", "224.0.0.0/3", "::/127", "fc00::/7", "fe80::/10", "ff00::/8"}) {
                    list << QHostAddress::parseSubnet(QLatin1String(range));
                }
                return list;
            }();
            // An IPv4 address may be written as an IPv6 one.
            bool isV4 = false;
            const auto v4 = address.toIPv4Address(&isV4);
            if (isV4) address = QHostAddress(v4);
            return std::any_of(ranges.begin(), ranges.end(), [&](const auto &range) { return address.isInSubnet(range); });
        }

        bool isLocalName(const QString &name) {
            static const QStringList zones{u"lan"_s, u"localdomain"_s, u"example"_s, u"invalid"_s, u"localhost"_s,
                                           u"test"_s, u"local"_s, u"home.arpa"_s, u"internal"_s};
            const bool isInZone = std::any_of(zones.begin(), zones.end(), [&](const QString &zone) { return name == zone || name.endsWith(u'.' + zone); });
            // Without a dot only the search domain of the local network can make something of it.
            static const QRegularExpression oneWord(u"^[a-z]([a-z0-9-]{0,61}[a-z0-9])?$"_s);
            return isInZone || oneWord.match(name).hasMatch();
        }
    }

    bool IsPrivateHost(const QString &host) {
        auto name = host.trimmed().toLower().remove(u'[').remove(u']');
        if (name.endsWith(u'.')) name.chop(1);
        QHostAddress address;
        return address.setAddress(name) ? isPrivateAddress(address) : isLocalName(name);
    }
}
