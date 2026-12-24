// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WebDavListing.h"

#include "include/base/Compatibility.h"

#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QXmlStreamReader>

#include <utility>

namespace Engine::WebDav {
    namespace {
        // What an answer says about one address: the text of the elements that matter here.
        struct ListedAddress {
            QString href;
            QString length;
            QString modified;
            bool folder = false;

            // Where the text of an element goes; null for elements that do not matter.
            QString *placeFor(QStringView element) {
                if (element == QLatin1String("href")) return &href;
                if (element == QLatin1String("getcontentlength")) return &length;
                if (element == QLatin1String("getlastmodified")) return &modified;
                return nullptr;
            }
        };

        // "Wed, 23 Dec 2026 10:00:00 GMT", or the form of mails, which is all that Qt knows: there the zone is a number.
        QDateTime webDavDate(const QString &text) {
            if (const auto date = QDateTime::fromString(text, Qt::RFC2822Date); date.isValid()) return date.toUTC();
            static const QRegularExpression form(QStringLiteral("^(.+) (\\S+) GMT$"));
            const auto match = form.match(text);
            // Read apart: together they would be taken for local time, where an hour of the year may be missing.
            const auto day = QLocale::c().toDate(match.captured(1), QStringLiteral("ddd, d MMM yyyy"));
            const auto time = QTime::fromString(match.captured(2), QStringLiteral("HH:mm:ss"));
            return day.isValid() && time.isValid() ? QDateTime(day, time, QTimeZone::utc()).toUTC() : QDateTime();
        }

        QString withoutLastSlash(QString path) {
            while (path.endsWith(u'/')) path.chop(1);
            return path;
        }

        // The name of a backup in the folder; empty for everything else. Servers write addresses as they like: with or without
        // the host, relative, with more or fewer characters encoded.
        QString backupNameOf(const ListedAddress &listed, const QUrl &folder) {
            if (listed.folder || listed.href.isEmpty()) return {};
            const auto url = folder.resolved(QUrl::fromEncoded(listed.href.toUtf8(), QUrl::TolerantMode));
            const auto own = withoutLastSlash(folder.path(QUrl::FullyDecoded));
            if (withoutLastSlash(url.path(QUrl::FullyDecoded)) == own) return {};
            // Split before it is decoded, so that an encoded slash is seen as a part of the name and refused.
            const auto name = QUrl::fromPercentEncoding(url.path(QUrl::FullyEncoded).section(u'/', -1).toUtf8());
            return IsBackupName(name) ? name : QString();
        }

        File listedFile(const QString &name, const ListedAddress &listed) {
            bool isNumber = false;
            const auto size = listed.length.toLongLong(&isNumber);
            return {name, isNumber && size >= 0 ? size : -1, webDavDate(listed.modified)};
        }
    }

    bool IsBackupName(const QString &name) {
        return Fenosa::Compat::isBackupFileName(name) && !name.contains(u'/') && !name.contains(u'\\');
    }

    std::optional<QList<File>> ReadListing(const QByteArray &xml, const QUrl &folder) {
        QXmlStreamReader reader(xml);
        QList<File> files;
        QSet<QString> names;
        bool isListing = false;
        std::optional<ListedAddress> current; // only inside of a response
        while (!reader.atEnd()) {
            const auto token = reader.readNext();
            // Servers choose the prefix, so the namespace is what counts.
            if ((token != QXmlStreamReader::StartElement && token != QXmlStreamReader::EndElement) || reader.namespaceUri() != QLatin1String("DAV:"))
                continue;
            const auto element = reader.name();
            if (token == QXmlStreamReader::StartElement) {
                if (element == QLatin1String("multistatus")) isListing = true;
                else if (element == QLatin1String("response")) current.emplace();
                else if (!current) continue;
                else if (element == QLatin1String("collection")) current->folder = true;
                else if (auto *place = current->placeFor(element)) {
                    const auto text = reader.readElementText(QXmlStreamReader::SkipChildElements).trimmed();
                    if (place->isEmpty()) *place = text;
                }
            } else if (current && element == QLatin1String("response")) {
                if (const auto name = backupNameOf(*current, folder); !name.isEmpty() && !names.contains(name)) {
                    names.insert(name);
                    files << listedFile(name, *current);
                }
                current.reset();
            }
        }
        return isListing && !reader.hasError() ? std::optional(std::move(files)) : std::nullopt;
    }
}
