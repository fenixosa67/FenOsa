// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/AmneziaExport.h"

#include "include/base/Text.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/reading/Formats.h"
#include "include/subscription/reading/JsonText.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QtEndian>

namespace Subscription::Reading {
namespace {
    // Qt's compressed format begins with the size of the content. qUncompress reserves that much without a doubt,
    // so an absurd size, or something that is not compressed at all, is told apart first.
    QByteArray inflated(const QByteArray &data) {
        constexpr quint32 largest = 16 * 1024 * 1024;
        constexpr qsizetype headerLength = 6;
        if (data.size() < headerLength) return {};
        const auto size = qFromBigEndian<quint32>(data.constData());
        const auto zlibHeader = qFromBigEndian<quint16>(data.constData() + 4);
        const bool isDeflate = (zlibHeader >> 8 & 0x0F) == 8 && zlibHeader % 31 == 0;
        return size > 0 && size <= largest && isDeflate ? qUncompress(data) : QByteArray();
    }

    QByteArray payloadOf(const QString &encoded) {
        auto data = DecodeB64IfValid(encoded);
        if (data.isEmpty()) data = DecodeB64IfValid(encoded, QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const auto content = inflated(data);
        return content.isEmpty() ? data : content;
    }

    // Without comment and blanks.
    QString essenceOf(const QString &line) {
        return line.section(u'#', 0, 0).trimmed();
    }

    // Amnezia notes the MTU beside the config instead of in it. One that is in the config stays.
    QString withMtu(const QString &config, const QJsonValue &noted) {
        const int mtu = noted.toVariant().toInt();
        if (mtu <= 0) return config;
        auto lines = config.split(u'\n');
        qsizetype place = 0;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto line = essenceOf(lines[i]);
            if (place == 0 && line.compare(QLatin1String("[Interface]"), Qt::CaseInsensitive) == 0) place = i + 1;
            if (line.contains(u'=') && line.section(u'=', 0, 0).trimmed().compare(QLatin1String("MTU"), Qt::CaseInsensitive) == 0) return config;
        }
        if (place == 0) return config;
        lines.insert(place, QStringLiteral("MTU = %1").arg(mtu));
        return lines.join(u'\n');
    }

    // "last_config" is an object, the same object as text, or simply the config.
    QByteArray configOf(const QJsonObject &protocol) {
        const auto last = protocol["last_config"];
        const auto settings = last.isString() ? QJsonDocument::fromJson(last.toString().toUtf8()).object() : last.toObject();
        const bool isBare = last.isString() && !settings.contains("config");
        const auto config = isBare ? last.toString() : settings["config"].toString();
        const auto text = config.toUtf8();
        return IsWireGuard(Text::bytes(text)) ? withMtu(config, settings["mtu"]).toUtf8() : text;
    }

    QList<EnclosedConfig> configsIn(const QJsonArray &containers, const QString &name) {
        QList<EnclosedConfig> configs;
        QStringList kinds;
        int wireGuards = 0;
        for (const auto &item : containers) {
            const auto container = item.toObject();
            for (const auto &part : container) {
                auto text = configOf(part.toObject());
                if (text.isEmpty()) continue;
                const bool isWireGuard = IsWireGuard(Text::bytes(text));
                wireGuards += isWireGuard ? 1 : 0;
                kinds << (isWireGuard ? container["container"].toString().trimmed() : QString());
                configs << EnclosedConfig{std::move(text), name};
            }
        }
        // Otherwise they would all have the same name.
        if (wireGuards < 2 || name.isEmpty()) return configs;
        for (qsizetype i = 0; i < configs.size(); ++i) {
            if (!kinds[i].isEmpty()) configs[i].name += QStringLiteral(" (%1)").arg(kinds[i]);
        }
        return configs;
    }

    QString nameIn(const QJsonObject &server) {
        const auto description = server["description"].toString().trimmed();
        return description.isEmpty() ? server["name"].toString().trimmed() : description;
    }
}

    AmneziaExport OpenAmneziaLink(const QString &link) {
        AmneziaExport opened;
        const auto address = link.mid(link.indexOf(QLatin1String("://")) + 3);
        const auto hash = address.indexOf(u'#');
        if (hash >= 0) opened.name = QUrl::fromPercentEncoding(address.mid(hash + 1).toUtf8()).trimmed();
        const auto data = payloadOf(QUrl::fromPercentEncoding((hash >= 0 ? address.left(hash) : address).toUtf8()));
        if (data.isEmpty()) {
            opened.problem = QCoreApplication::translate("Validation", "The vpn:// link could not be decoded.");
            return opened;
        }

        const auto text = Text::trimmed(Text::bytes(data));
        QJsonObject server;
        if (text.starts_with('{')) {
            QJsonParseError error{};
            server = QJsonDocument::fromJson(Text::borrowed(text), &error).object();
            if (error.error != QJsonParseError::NoError) {
                opened.problem = JsonProblem(text, error);
                return opened;
            }
        }
        if (server.contains("containers")) {
            opened.configs = configsIn(server["containers"].toArray(), opened.name.isEmpty() ? nameIn(server) : opened.name);
        } else {
            opened.configs = {{data, opened.name}};
        }
        return opened;
    }
}
