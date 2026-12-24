// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/FlatToml.h"

#include <QHash>
#include <QJsonArray>

#include <cmath>

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Goes through the text once. A step that fails leaves the rest unread: the whole text is then given up.
        class FlatTomlReader {
        public:
            explicit FlatTomlReader(QStringView text) : rest(text) {}

            std::optional<TomlEntries> entries() {
                constexpr qsizetype most = 512;
                TomlEntries found;
                QHash<QString, qsizetype> places;
                for (skipBlank(true); !rest.isEmpty(); skipBlank(true)) {
                    if (rest.startsWith(u'[')) {
                        skipLine();
                        continue;
                    }
                    const auto key = takeWhile([](QChar c) { return c.isLetterOrNumber() || c == u'_' || c == u'-'; }).toString();
                    skipBlank(false);
                    if (key.isEmpty() || !take(u'=')) return {};
                    skipBlank(false);
                    const auto value = readValue();
                    skipBlank(false);
                    if (!value || !(rest.isEmpty() || rest.startsWith(u'\n'))) return {};
                    if (!places.contains(key)) {
                        if (found.size() == most) return {};
                        places.insert(key, found.size());
                        found.emplaceBack(key, *value);
                    }
                    found[places.value(key)].second = *value;
                }
                return found;
            }

        private:
            bool take(QChar wanted) {
                if (!rest.startsWith(wanted)) return false;
                rest = rest.sliced(1);
                return true;
            }

            template <typename Fits>
            QStringView takeWhile(Fits fits) {
                qsizetype length = 0;
                while (length < rest.size() && fits(rest.at(length))) ++length;
                const auto taken = rest.first(length);
                rest = rest.sliced(length);
                return taken;
            }

            void skipLine() {
                takeWhile([](QChar c) { return c != u'\n'; });
            }

            // With the remarks.
            void skipBlank(bool isOverLines) {
                const auto isBlank = [isOverLines](QChar c) { return c == u' ' || c == u'\t' || c == u'\r' || (isOverLines && c == u'\n'); };
                for (takeWhile(isBlank); rest.startsWith(u'#'); takeWhile(isBlank)) skipLine();
            }

            std::optional<QJsonValue> readValue() {
                if (rest.startsWith(u'[')) return readList();
                return readPlain();
            }

            std::optional<QJsonValue> readList() {
                constexpr qsizetype most = 4096;
                QJsonArray items;
                take(u'[');
                for (skipBlank(true); !take(u']'); skipBlank(true)) {
                    const auto item = readPlain();
                    if (!item || items.size() == most) return {};
                    items.append(*item);
                    skipBlank(true);
                    if (!take(u',') && !rest.startsWith(u']')) return {};
                }
                return items;
            }

            std::optional<QJsonValue> readPlain() {
                if (rest.startsWith(u'"') || rest.startsWith(u'\'')) return readText();
                const auto word = takeWhile([](QChar c) { return !u",]#\n\r\t "_s.contains(c); });
                if (word == "true"_L1 || word == "false"_L1) return QJsonValue(word == "true"_L1);
                bool isNumber = false;
                const double number = word.toString().remove(u'_').toDouble(&isNumber);
                return isNumber && std::isfinite(number) ? std::optional(QJsonValue(number)) : std::nullopt;
            }

            std::optional<QJsonValue> readText() {
                const auto quote = rest.first(1).front();
                take(quote);
                QString text;
                while (!take(quote)) {
                    if (rest.isEmpty() || rest.startsWith(u'\n')) return {};
                    // Between single quotes a backslash is only a backslash.
                    if (quote == u'"' && take(u'\\')) {
                        const auto meant = readEscaped();
                        if (!meant) return {};
                        text += *meant;
                    } else {
                        text += rest.front();
                        rest = rest.sliced(1);
                    }
                }
                return QJsonValue(text);
            }

            std::optional<QString> readEscaped() {
                static const QHash<QChar, QChar> meanings{{u'n', u'\n'}, {u't', u'\t'}, {u'r', u'\r'}, {u'b', u'\b'}, {u'f', u'\f'}, {u'"', u'"'}, {u'\\', u'\\'}};
                if (take(u'u')) return readCode(4);
                if (take(u'U')) return readCode(8);
                if (rest.isEmpty() || !meanings.contains(rest.front())) return {};
                const QString meant(meanings.value(rest.front()));
                rest = rest.sliced(1);
                return meant;
            }

            std::optional<QString> readCode(qsizetype digits) {
                const auto hex = rest.first(std::min(digits, rest.size()));
                const bool isHex = std::all_of(hex.begin(), hex.end(), [](QChar c) { return "0123456789abcdefABCDEF"_L1.contains(c); });
                const char32_t code = hex.toUInt(nullptr, 16);
                if (hex.size() != digits || !isHex || code > 0x10FFFF || QChar::isSurrogate(code)) return {};
                rest = rest.sliced(digits);
                return QString::fromUcs4(&code, 1);
            }

            QStringView rest;
        };
    }

    std::optional<TomlEntries> ReadFlatToml(const QString &text) {
        return FlatTomlReader(text).entries();
    }
} // namespace Configs
