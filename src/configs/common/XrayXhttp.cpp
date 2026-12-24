// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayXhttp.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <climits>
#include <cmath>
#include <variant>
#include <vector>

#include "include/base/Json.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/XrayTransports.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // --- What Xray allows ---

        struct XhttpRange {
            qint64 from = 0, to = 0;
            bool isValid = false;
        };

        QString xhttpRangeProblem(const QString &text) {
            return Validation::IntOrRange(text, INT_MIN, INT_MAX, Validation::Empty::Allowed, true);
        }

        // "5" or "-5--1". Xray turns a reversed range around.
        XhttpRange xhttpRange(const QString &text) {
            const auto usual = text.trimmed();
            if (usual.isEmpty()) return {0, 0, true};
            if (!xhttpRangeProblem(usual).isEmpty()) return {};
            const auto dash = usual.indexOf(u'-', usual.startsWith(u'-') ? 1 : 0);
            const auto from = Validation::ToInt(dash < 0 ? usual : usual.left(dash)).value_or(0);
            const auto to = Validation::ToInt(dash < 0 ? usual : usual.mid(dash + 1)).value_or(0);
            return {std::min(from, to), std::max(from, to), true};
        }

        // Zero means Xray's own value here.
        QString xhttpPositiveRangeProblem(const QString &text) {
            const auto range = xhttpRange(text);
            if (!range.isValid) return xhttpRangeProblem(text);
            if ((range.from == 0 && range.to == 0) || (range.from > 0 && range.to > 0)) return {};
            return ValidationText::tr("Both bounds must be greater than 0, for example 100-1000.");
        }

        QString xhttpModeProblem(const QString &mode) {
            return Validation::OneOf(mode, QStringList{u""_s} + XrayXHTTPModes);
        }

        QString xhttpPaddingMethodProblem(const QString &method) {
            return Validation::OneOf(method, {u""_s, u"repeat-x"_s, u"tokenish"_s});
        }

        QString xhttpPaddingPlacementProblem(const QString &placement) {
            return Validation::OneOf(placement, {u""_s, u"queryInHeader"_s, u"cookie"_s, u"header"_s, u"query"_s});
        }

        QString xhttpMetaPlacementProblem(const QString &placement) {
            return Validation::OneOf(placement, {u""_s, u"path"_s, u"cookie"_s, u"header"_s, u"query"_s});
        }

        QString xhttpDataPlacementProblem(const QString &placement) {
            return Validation::OneOf(placement, {u""_s, u"auto"_s, u"body"_s, u"cookie"_s, u"header"_s});
        }

        // The session IDs of a table and a length have to be many enough: Xray adds up size^length over the range.
        QString xhttpSessionProblem(const QString &table, const QString &length) {
            static const auto digits = u"0123456789"_s, small = u"abcdefghijklmnopqrstuvwxyz"_s, large = small.toUpper();
            static const QHash<QString, QString> named{
                {u"ALPHABET"_s, large}, {u"Alphabet"_s, large + small}, {u"alphabet"_s, small},
                {u"BASE36"_s, digits + large}, {u"Base62"_s, digits + large + small}, {u"base36"_s, digits + small},
                {u"HEX"_s, digits + large.left(6)}, {u"hex"_s, digits + small.left(6)}, {u"number"_s, digits},
            };
            const auto range = xhttpRange(length);
            if (table.isEmpty() || !range.isValid) return {};
            if (range.from <= 0) return ValidationText::tr("Set a session ID length that starts above 0, for example 8-16.");

            const auto letters = named.value(table, table).toUtf8();
            constexpr double enough = 2147483648.0;
            double room = letters.size() == 1 ? double(range.to - range.from + 1) : 0;
            for (auto size = range.from; letters.size() != 1 && size <= range.to && room < enough; ++size) {
                room += std::pow(double(letters.size()), double(size));
            }
            if (room < enough) {
                return ValidationText::tr("The table and length allow too few session IDs; use a longer length (for example 8-16) or a larger table.");
            }
            const bool isAscii = std::all_of(letters.begin(), letters.end(), [](char letter) { return static_cast<unsigned char>(letter) < 0x80; });
            return isAscii ? QString() : ValidationText::tr("The table must contain only ASCII characters.");
        }

        // --- The settings ---

        struct XhttpSetting {
            // An OldName is only read, and before the name that Xray has now.
            enum class Form { Plain, Range, OldName };

            const char *key;
            std::variant<QString xrayXHTTP::*, bool xrayXHTTP::*, int xrayXHTTP::*, long long xrayXHTTP::*> field;
            Form form = Form::Plain;
            QString (*problem)(const QString &) = nullptr;
            // Links of other programs have some settings outside extra.
            const char *linkKey = nullptr;
        };

        struct XhttpSettings {
            // Stands before the key in remarks.
            QString prefix;
            std::vector<XhttpSetting> list;
            // Xray's name by the one without case and separators.
            QHash<QString, QString> names;
        };

        // Go ignores the case, and forks of sing-box write snake_case.
        QString foldXhttpName(const QString &name) {
            return QString(name).remove(u'_').remove(u'-').toCaseFolded();
        }

        XhttpSettings xhttpSettings(const QString &prefix, const std::vector<XhttpSetting> &list, const QStringList &others) {
            XhttpSettings settings{prefix, list, {}};
            for (const auto &setting : list) settings.names.insert(foldXhttpName(QString::fromLatin1(setting.key)), QString::fromLatin1(setting.key));
            for (const auto &name : others) settings.names.insert(foldXhttpName(name), name);
            return settings;
        }

        const XhttpSettings &extraSettings() {
            using X = xrayXHTTP;
            using enum XhttpSetting::Form;
            static const auto settings = xhttpSettings({}, {
                {"xPaddingBytes", &X::xPaddingBytes, Range, &xhttpPositiveRangeProblem, "x_padding_bytes"},
                {"scMaxEachPostBytes", &X::scMaxEachPostBytes, Range, &xhttpPositiveRangeProblem, "sc_max_each_post_bytes"},
                {"xPaddingMethod", &X::xPaddingMethod, Plain, &xhttpPaddingMethodProblem},
                {"xPaddingPlacement", &X::xPaddingPlacement, Plain, &xhttpPaddingPlacementProblem},
                {"xPaddingObfsMode", &X::xPaddingObfsMode},
                {"xPaddingKey", &X::xPaddingKey},
                {"xPaddingHeader", &X::xPaddingHeader},
                {"uplinkHTTPMethod", &X::uplinkHTTPMethod},
                {"uplinkDataPlacement", &X::uplinkDataPlacement, Plain, &xhttpDataPlacementProblem},
                {"uplinkDataKey", &X::uplinkDataKey},
                {"sessionPlacement", &X::sessionIDPlacement, OldName},
                {"sessionIDPlacement", &X::sessionIDPlacement, Plain, &xhttpMetaPlacementProblem},
                {"sessionKey", &X::sessionIDKey, OldName},
                {"sessionIDKey", &X::sessionIDKey},
                {"sessionIDTable", &X::sessionIDTable},
                {"seqPlacement", &X::seqPlacement, Plain, &xhttpMetaPlacementProblem},
                {"seqKey", &X::seqKey},
                {"sessionIDLength", &X::sessionIDLength, Range, &xhttpRangeProblem},
                {"uplinkChunkSize", &X::uplinkChunkSize, Range, &xhttpRangeProblem},
                {"scMinPostsIntervalMs", &X::scMinPostsIntervalMs, Range, &xhttpRangeProblem, "sc_min_posts_interval_ms"},
                {"scStreamUpServerSecs", &X::scStreamUpServerSecs, Range, &xhttpRangeProblem},
                {"scMaxBufferedPosts", &X::scMaxBufferedPosts},
                {"serverMaxHeaderBytes", &X::serverMaxHeaderBytes},
                {"noGRPCHeader", &X::noGRPCHeader, Plain, nullptr, "no_grpc_header"},
                {"noSSEHeader", &X::noSSEHeader},
            }, {u"headers"_s, u"xmux"_s, u"downloadSettings"_s});
            return settings;
        }

        const XhttpSettings &xmuxSettings() {
            using X = xrayXHTTP;
            using enum XhttpSetting::Form;
            static const auto settings = xhttpSettings(u"xmux."_s, {
                {"maxConcurrency", &X::maxConcurrency, Range, &xhttpRangeProblem, "max_concurrency"},
                {"maxConnections", &X::maxConnections, Range, &xhttpRangeProblem, "max_connections"},
                {"cMaxReuseTimes", &X::cMaxReuseTimes, Range, &xhttpRangeProblem, "max_reuse_times"},
                {"hMaxRequestTimes", &X::hMaxRequestTimes, Range, &xhttpRangeProblem, "max_request_times"},
                {"hMaxReusableSecs", &X::hMaxReusableSecs, Range, &xhttpRangeProblem, "max_reusable_secs"},
                {"hKeepAlivePeriod", &X::hKeepAlivePeriod, Plain, nullptr, "keep_alive_period"},
            }, {});
            return settings;
        }

        // --- Reading ---

        // Every key under Xray's name for it. The exact one counts more than one in another case, and that more than snake_case.
        QJsonObject withXrayNames(const QJsonObject &object, const XhttpSettings &settings) {
            QJsonObject usual;
            QHash<QString, int> ranks;
            for (auto item = object.begin(); item != object.end(); ++item) {
                const auto name = settings.names.value(foldXhttpName(item.key()), item.key());
                const int rank = item.key() == name ? 2 : item.key().compare(name, Qt::CaseInsensitive) == 0 ? 1 : 0;
                if (ranks.value(name) > rank) continue;
                ranks.insert(name, rank);
                usual.insert(name, item.value());
            }
            return usual;
        }

        // A number, "a-b", or the {"from": a, "to": b} of sing-box's forks.
        QString xhttpRangeText(const QJsonValue &value) {
            if (!value.isObject()) return value.toVariant().toString();
            const auto from = value["from"_L1].toVariant().toString(), to = value["to"_L1].toVariant().toString();
            if (from.isEmpty() || to.isEmpty() || from == to) return from.isEmpty() ? to : from;
            return from + u'-' + to;
        }

        // Careless programs write 1 or "true", which Xray would refuse.
        bool xhttpSwitch(const QJsonValue &value) {
            if (value.isDouble()) return value.toDouble() != 0;
            const auto text = value.toString().trimmed();
            return value.toBool() || text == "1"_L1 || text.compare("true"_L1, Qt::CaseInsensitive) == 0;
        }

        // What no setting takes goes to `rest`.
        void readXhttpSettings(xrayXHTTP &into, const QJsonObject &usual, const XhttpSettings &settings, QJsonObject &rest) {
            for (const auto &setting : settings.list) {
                const auto value = usual.value(QLatin1StringView(setting.key));
                if (value.isUndefined()) continue;
                std::visit([&]<typename Value>(Value xrayXHTTP::*field) {
                    if constexpr (std::is_same_v<Value, bool>) into.*field = xhttpSwitch(value);
                    else if constexpr (std::is_same_v<Value, int>) into.*field = value.toVariant().toInt();
                    else if constexpr (std::is_same_v<Value, long long>) into.*field = value.toVariant().toLongLong();
                    else into.*field = setting.form == XhttpSetting::Form::Range ? xhttpRangeText(value) : value.toString();
                }, setting.field);
            }
            for (auto item = usual.begin(); item != usual.end(); ++item) {
                if (!settings.names.contains(foldXhttpName(item.key()))) rest.insert(item.key(), item.value());
            }
        }

        void readXhttpLinkKeys(xrayXHTTP &into, const Wire::LinkIn &link, const XhttpSettings &settings) {
            for (const auto &setting : settings.list) {
                const auto key = QString::fromLatin1(setting.linkKey);
                if (setting.linkKey == nullptr || !link.has(key)) continue;
                const auto text = link.text(key);
                std::visit([&]<typename Value>(Value xrayXHTTP::*field) {
                    if constexpr (std::is_same_v<Value, bool>) {
                        into.*field = text == "1"_L1 || text == "true"_L1;
                    } else if constexpr (std::is_same_v<Value, QString>) {
                        into.*field = text;
                    } else if (const auto number = text.trimmed(); AcceptOptional(key, Validation::Int(number, LLONG_MIN, LLONG_MAX), number)) {
                        into.*field = static_cast<Value>(number.toLongLong());
                    }
                }, setting.field);
            }
        }

        void dropUnusableXhttp(xrayXHTTP &from, const XhttpSettings &settings) {
            for (const auto &setting : settings.list) {
                const auto field = std::get_if<QString xrayXHTTP::*>(&setting.field);
                if (field == nullptr || setting.problem == nullptr) continue;
                auto &text = from.**field;
                if (!AcceptOptional(settings.prefix + QLatin1StringView(setting.key), setting.problem(text), text)) text.clear();
            }
        }

        void writeXhttpSettings(const xrayXHTTP &from, const XhttpSettings &settings, QJsonObject &into) {
            for (const auto &setting : settings.list) {
                if (setting.form == XhttpSetting::Form::OldName) continue;
                std::visit([&](auto field) {
                    const auto &value = from.*field;
                    if (value != std::decay_t<decltype(value)>()) into.insert(QLatin1StringView(setting.key), value);
                }, setting.field);
            }
        }

        void checkXhttpSettings(const xrayXHTTP &from, const XhttpSettings &settings, const XrayReport &report) {
            for (const auto &setting : settings.list) {
                const auto field = std::get_if<QString xrayXHTTP::*>(&setting.field);
                if (field == nullptr || setting.problem == nullptr) continue;
                const auto &text = from.**field;
                report.error(settings.prefix + QLatin1StringView(setting.key), setting.problem(text), text);
            }
        }

        // Python prints a dictionary with single quotes, True, False and None.
        QString jsonFromPython(const QString &text) {
            static const QHash<QString, QString> words{{u"True"_s, u"true"_s}, {u"False"_s, u"false"_s}, {u"None"_s, u"null"_s}};
            QString json;
            QChar quote;
            for (qsizetype i = 0; i < text.size(); ++i) {
                const auto letter = text[i];
                const bool isQuoted = !quote.isNull();
                if (isQuoted && letter == u'\\' && i + 1 < text.size()) {
                    // JSON has no such escape as \'.
                    const auto next = text[++i];
                    if (next != u'\'') json += letter;
                    json += next;
                } else if (isQuoted ? letter == quote : letter == u'\'' || letter == u'"') {
                    quote = isQuoted ? QChar() : letter;
                    json += u'"';
                } else if (!isQuoted && letter.isLetter()) {
                    auto end = i;
                    while (end < text.size() && (text[end].isLetterOrNumber() || text[end] == u'_')) ++end;
                    const auto word = text.sliced(i, end - i);
                    json += words.value(word, word);
                    i = end - 1;
                } else {
                    if (letter == u'"') json += u'\\';
                    json += letter;
                }
            }
            return json;
        }

        void reportUnreadableExtra(const QString &text) {
            const auto usual = text.trimmed();
            // Nothing is lost with an empty object.
            if (usual.isEmpty() || QJsonDocument::fromJson(usual.toUtf8()).isObject()) return;
            ParseDiag::Warn(u"extra"_s, ValidationText::tr("The extra value is not a valid JSON object, so it was ignored."));
        }
    }

    void xrayXHTTP::readExtra(const QJsonObject &extra) {
        const auto usual = withXrayNames(extra, extraSettings());
        readXhttpSettings(*this, usual, extraSettings(), rawExtra);
        readXhttpSettings(*this, withXrayNames(usual["xmux"_L1].toObject(), xmuxSettings()), xmuxSettings(), rawXmux);

        const auto pairs = usual["headers"_L1], download = usual["downloadSettings"_L1];
        if (pairs.isObject()) headers = jsonObjectToQStringList(pairs.toObject());
        else if (pairs.isArray()) headers = QJsonArray2QListString(pairs.toArray());
        if (download.isObject()) downloadSettings = QJsonObject2QString(download.toObject(), true);
        else if (download.isString()) downloadSettings = download.toString();
    }

    bool xrayXHTTP::readExtraText(const QString &text) {
        auto extra = QString2QJsonObject(text);
        if (extra.isEmpty()) extra = QString2QJsonObject(jsonFromPython(text));
        if (!extra.isEmpty()) readExtra(extra);
        return !extra.isEmpty();
    }

    void xrayXHTTP::moveHostHeader() {
        for (qsizetype i = 0; i + 1 < headers.size();) {
            if (headers[i].trimmed().compare("Host"_L1, Qt::CaseInsensitive) != 0) {
                i += 2;
                continue;
            }
            if (host.isEmpty()) host = toAceHost(headers[i + 1].trimmed());
            headers.remove(i, 2);
        }
    }

    void xrayXHTTP::dropUnusable() {
        if (!AcceptOptional(u"mode"_s, xhttpModeProblem(mode), mode)) mode = u"auto"_s;
        moveHostHeader();
        dropUnusableXhttp(*this, extraSettings());
        dropUnusableXhttp(*this, xmuxSettings());
    }

    void xrayXHTTP::readLink(const Wire::LinkIn &link) {
        if (link.has(u"host"_s)) host = link.text(u"host"_s);
        if (link.has(u"path"_s)) path = link.text(u"path"_s);
        if (link.has(u"mode"_s)) mode = link.text(u"mode"_s);
        if (link.has(u"extra"_s)) {
            // A plus is more likely a space here, as in the name of a browser.
            const auto readings = queryValueDecodings(link.query(), u"extra"_s, true);
            const bool isRead = std::any_of(readings.begin(), readings.end(), [this](const QString &text) { return readExtraText(text); });
            if (!isRead) reportUnreadableExtra(readings.first());
        }
        if (link.has(u"headers"_s)) headers = XrayHeadersFromLink(link.text(u"headers"_s), u"headers"_s);
        readXhttpLinkKeys(*this, link, extraSettings());
        readXhttpLinkKeys(*this, link, xmuxSettings());
        dropUnusable();
    }

    void xrayXHTTP::readSaved(const QJsonObject &object) {
        auto others = object;
        for (const auto &[key, field] : {std::pair{"host"_L1, &host}, std::pair{"path"_L1, &path}, std::pair{"mode"_L1, &mode}}) {
            if (const auto value = others.take(key); !value.isUndefined()) *field = value.toString();
        }
        const auto extra = others.take("extra"_L1);
        if (extra.isUndefined()) {
            readExtra(others);
        } else {
            // Even an empty extra makes Xray skip what stands next to it.
            if (!others.isEmpty()) {
                ParseDiag::Warn(u"extra"_s, ValidationText::tr("Xray reads only host, path and mode next to extra, so these keys were ignored."), others.keys().join(", "_L1));
            }
            if (extra.isObject()) readExtra(extra.toObject());
            else if (extra.isString() && !readExtraText(extra.toString())) reportUnreadableExtra(extra.toString());
        }
        if (ParseDiag::Active()) dropUnusable();
    }

    void xrayXHTTP::writeLink(QUrlQuery &into) const {
        for (const auto &[key, text] : {std::pair{u"host"_s, host}, std::pair{u"path"_s, path}, std::pair{u"mode"_s, mode}}) {
            if (!text.isEmpty()) into.addQueryItem(key, queryText(text));
        }
        const auto extra = saved()["extra"_L1].toObject();
        if (!extra.isEmpty()) into.addQueryItem(u"extra"_s, queryLiteral(QJsonObject2QString(extra, true)));
        if (!headers.isEmpty()) into.addQueryItem(u"headers"_s, queryLiteral(headers.join(u'|')));
    }

    QJsonObject xrayXHTTP::saved() const {
        auto xmux = rawXmux, extra = rawExtra;
        writeXhttpSettings(*this, xmuxSettings(), xmux);
        writeXhttpSettings(*this, extraSettings(), extra);
        if (!xmux.isEmpty()) extra.insert("xmux"_L1, xmux);
        if (!headers.isEmpty()) extra.insert("headers"_L1, qStringListToJsonObject(headers));
        // Xray refuses a second connection in the mode that needs only one request.
        const auto download = QString2QJsonObject(downloadSettings);
        if (!download.isEmpty() && mode != "stream-one"_L1) extra.insert("downloadSettings"_L1, download);

        QJsonObject object;
        if (!host.isEmpty()) object.insert("host"_L1, toAceHost(host));
        if (!path.isEmpty()) object.insert("path"_L1, path);
        if (!mode.isEmpty()) object.insert("mode"_L1, mode);
        if (!extra.isEmpty()) object.insert("extra"_L1, extra);
        return object;
    }

    void xrayXHTTP::check(const XrayReport &report) const {
        report.error(u"mode"_s, xhttpModeProblem(mode), mode);
        const auto extra = report.within(u"extra"_s);
        extra.error(u"headers"_s, Checks::XrayHeadersHost(headers));
        checkXhttpSettings(*this, extraSettings(), extra);
        checkXhttpSettings(*this, xmuxSettings(), extra);
        checkTogether(extra);
    }

    void xrayXHTTP::checkTogether(const XrayReport &extra) const {
        // Xray looks at the mode as it is written, before it chooses one for "auto".
        const bool isPacketUp = mode.trimmed() == "packet-up"_L1;
        const auto placement = uplinkDataPlacement.trimmed();
        if (!isPacketUp && uplinkHTTPMethod.trimmed().toUpper() == "GET"_L1) {
            extra.error(u"uplinkHTTPMethod"_s, ValidationText::tr("GET uploads need the packet-up mode."), uplinkHTTPMethod);
        }
        extra.warning(u"uplinkHTTPMethod"_s, Validation::HttpToken(uplinkHTTPMethod), uplinkHTTPMethod);
        if (!isPacketUp && (placement == "cookie"_L1 || placement == "header"_L1)) {
            extra.error(u"uplinkDataPlacement"_s, ValidationText::tr("Cookie and header placement need the packet-up mode."), uplinkDataPlacement);
        }
        extra.error(u"sessionIDTable"_s, xhttpSessionProblem(sessionIDTable, sessionIDLength));
        extra.error(u"serverMaxHeaderBytes"_s, Validation::Int(QString::number(serverMaxHeaderBytes), 0, INT_MAX));
        if (xhttpRange(maxConnections).to > 0 && xhttpRange(maxConcurrency).to > 0) {
            extra.error(u"xmux.maxConnections"_s, ValidationText::tr("Set either Max Connections or Max Concurrency, not both."));
        }
    }
}
