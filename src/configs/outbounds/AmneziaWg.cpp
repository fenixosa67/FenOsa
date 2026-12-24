// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/AmneziaWg.h"

#include <QRegularExpression>

#include <algorithm>
#include <climits>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The most that S1 to S4 can be: the core takes no message above 1700 bytes, padding included.
        constexpr int amneziaPaddings[] = {1544, 1600, 1628, 1660};

        // Negative numbers are not written, so nothing is wrong with them.
        template <int kind>
        QString amneziaPadding(const QString &text) {
            constexpr int most = amneziaPaddings[kind];
            return Validation::ToInt(text).value_or(0) > most ? Validation::Int(text, 0, most) : QString();
        }

        // A number that came as text, 0 if it is none. The server has to have the same S1 to S4, the junk is only this side's matter.
        int amneziaNumber(const QString &name, const QString &text, const QString &shown) {
            const bool isShared = name.startsWith(u's');
            const auto problem = Validation::Int(text, 0, isShared ? amneziaPaddings[name[1].digitValue() - 1] : INT_MAX);
            if (!isShared) return AcceptOptional(shown, problem, text) ? text.trimmed().toInt() : 0;
            return ParseDiag::Accept(shown, problem, text, Validation::Severity::Error) ? text.trimmed().toInt() : 0;
        }

        QString amneziaRange(const QString &text) {
            return Validation::IntOrRange(text, 0, UINT_MAX);
        }

        // Hiddify writes the key as hexadecimal digits, the core reads Base64.
        QString amneziaKey(const QString &text) {
            const auto key = text.trimmed();
            const bool isHex = key.size() == 64 && Validation::Hex(key, 64, 64).isEmpty();
            return isHex ? QString::fromLatin1(QByteArray::fromHex(key.toLatin1()).toBase64()) : key;
        }

        // One tag of a pattern, without its brackets.
        QString amneziaTagProblem(const QString &tag) {
            const auto words = tag.simplified().split(u' ', Qt::SkipEmptyParts);
            if (words.isEmpty()) return ValidationText::tr("Empty tag <>. Use <b 0x...>, <r N>, <rc N>, <rd N>, <dz N>, <t>, <d> or <ds>.");
            const auto &name = words.first();
            auto argument = words.value(1);
            if (name == "b"_L1) {
                if (argument.startsWith("0x"_L1)) argument.remove(0, 2);
                const bool isGood = Validation::Hex(argument, 0, 0, true, Validation::Empty::Required).isEmpty();
                return isGood ? QString() : ValidationText::tr("<b> needs an even number of hex digits, for example <b 0x1a2b>.");
            }
            static const QStringList sized{u"r"_s, u"rc"_s, u"rd"_s, u"dz"_s}, plain{u"t"_s, u"d"_s, u"ds"_s};
            if (sized.contains(name)) {
                if (argument.startsWith(u'+')) argument.remove(0, 1);
                const bool isGood = Validation::ToInt(argument).value_or(-1) >= 0;
                return isGood ? QString() : ValidationText::tr("<%1> needs a whole number of bytes, for example <%1 16>.").arg(name);
            }
            if (plain.contains(name)) return {};
            return ValidationText::tr("Unknown tag <%1>. Use <b 0x...>, <r N>, <rc N>, <rd N>, <dz N>, <t>, <d> or <ds>.").arg(name);
        }

        // The core reads tags out of any text and sends nothing for the rest of it.
        QString amneziaPattern(const QString &pattern) {
            // It gets its settings line by line.
            if (pattern.contains(u'\n') || pattern.contains(u'\r')) return ValidationText::tr("Must not contain line breaks.");
            for (qsizetype start = pattern.indexOf(u'<'); start >= 0; start = pattern.indexOf(u'<', start)) {
                const auto end = pattern.indexOf(u'>', start);
                if (end < 0) return ValidationText::tr("A tag is missing its closing >.");
                if (const auto problem = amneziaTagProblem(pattern.sliced(start + 1, end - start - 1)); !problem.isEmpty()) return problem;
                start = end;
            }
            return {};
        }

        // A message is told by its first number, so no two kinds may share one.
        QString amneziaHeaderOverlap(const QStringList &headers) {
            QList<QPair<qint64, qint64>> ranges;
            for (const auto &header : headers) {
                if (!amneziaRange(header).isEmpty()) return {};
                const auto ends = header.split(u'-');
                const auto unset = ranges.size() + 1;
                ranges.append({Validation::ToInt(ends.first()).value_or(unset), Validation::ToInt(ends.last()).value_or(unset)});
            }
            for (qsizetype a = 0; a < ranges.size(); ++a) {
                for (qsizetype b = a + 1; b < ranges.size(); ++b) {
                    if (ranges[a].first > ranges[b].second || ranges[b].first > ranges[a].second) continue;
                    return ValidationText::tr("H%1 and H%2 overlap; each magic header needs its own number or range (unset ones are 1, 2, 3 and 4).").arg(a + 1).arg(b + 1);
                }
            }
            return {};
        }

        const Wire::Table<AmneziaWg> &amneziaTable() {
            using Wire::Setting;
            using A = AmneziaWg;
            const auto range = [](const char *key, QString A::*field) { return Setting(key, field).taken(&RangeFromJson).must(&amneziaRange); };
            const auto pattern = [](const char *key, QString A::*field) { return Setting(key, field).trimmed().must(&amneziaPattern).secret(); };
            static const Wire::Table<A> table{
                Setting("jc", &A::jc),
                Setting("jmin", &A::jmin),
                Setting("jmax", &A::jmax),
                Setting("s1", &A::s1).must(&amneziaPadding<0>).secret(),
                Setting("s2", &A::s2).must(&amneziaPadding<1>).secret(),
                Setting("s3", &A::s3).must(&amneziaPadding<2>).secret(),
                Setting("s4", &A::s4).must(&amneziaPadding<3>).secret(),
                range("h1", &A::h1), range("h2", &A::h2), range("h3", &A::h3), range("h4", &A::h4),
                pattern("i1", &A::i1), pattern("i2", &A::i2), pattern("i3", &A::i3), pattern("i4", &A::i4), pattern("i5", &A::i5),
                Setting("header_protection_key", &A::header_protection_key).tidied(&amneziaKey)
                    .must(Validation::Rules::Base64Key(32, false, true, Validation::Empty::Allowed)).secret(),
                range("content_padding_addition", &A::content_padding_addition),
                range("rekey_after_time", &A::rekey_after_time),
                range("rekey_timeout", &A::rekey_timeout),
                range("reject_after_time", &A::reject_after_time),
                range("keepalive_timeout", &A::keepalive_timeout),
                range("max_handshake_attempts", &A::max_handshake_attempts),
                Setting("random_trailers", &A::random_trailers),
                Setting("disable_cookies", &A::disable_cookies),
            };
            return table;
        }

        const QRegularExpression &amneziaCounterTag() {
            static const QRegularExpression counter(u"<\\s*c\\s*>"_s, QRegularExpression::CaseInsensitiveOption);
            return counter;
        }
    }

    QString RangeFromJson(const QJsonValue &value) {
        if (value.isString()) return value.toString().trimmed();
        // Not as an int: the numbers go up to 4294967295.
        if (value.isDouble()) return value.toVariant().toString();
        if (!value.isObject()) return {};
        const auto from = RangeFromJson(value["from"_L1]), to = RangeFromJson(value["to"_L1]);
        return from == to ? from : from + u'-' + to;
    }

    const QStringList &AmneziaWg::amneziaNames() {
        static const QStringList names{
            u"jc"_s, u"jmin"_s, u"jmax"_s, u"s1"_s, u"s2"_s, u"s3"_s, u"s4"_s, u"h1"_s, u"h2"_s, u"h3"_s, u"h4"_s, u"i1"_s, u"i2"_s, u"i3"_s, u"i4"_s, u"i5"_s,
            u"header_protection_key"_s, u"content_padding_addition"_s, u"rekey_after_time"_s, u"rekey_timeout"_s, u"reject_after_time"_s,
            u"keepalive_timeout"_s, u"max_handshake_attempts"_s, u"random_trailers"_s, u"disable_cookies"_s};
        return names;
    }

    QString AmneziaWg::amneziaName(const QString &spelling) {
        const auto plain = [](QString name) { return name.toLower().remove(u'_').remove(u'-'); };
        const auto &names = amneziaNames();
        const auto found = std::ranges::find(names, plain(spelling), plain);
        return found == names.end() ? QString() : *found;
    }

    void AmneziaWg::takeAmnezia(const QString &name, const QString &text, const QString &shown) {
        static const QStringList numbers{u"jc"_s, u"jmin"_s, u"jmax"_s, u"s1"_s, u"s2"_s, u"s3"_s, u"s4"_s};
        static const QStringList switches{u"random_trailers"_s, u"disable_cookies"_s}, yes{u"true"_s, u"1"_s, u"on"_s, u"yes"_s};
        QJsonValue value = text;
        if (numbers.contains(name)) value = amneziaNumber(name, text, shown);
        else if (switches.contains(name)) value = yes.contains(text.trimmed().toLower());
        readAmnezia({{name, value}});
    }

    void AmneziaWg::readAmnezia(const QJsonObject &from) {
        if (!std::ranges::any_of(amneziaNames(), [&from](const QString &name) { return from.contains(name); })) return;
        enable_amnezia = true;
        amneziaTable().read(*this, from);
    }

    QJsonObject AmneziaWg::amneziaSettings() const {
        QJsonObject object;
        if (enable_amnezia) amneziaTable().write(*this, object);
        return object;
    }

    void AmneziaWg::writeAmnezia(QUrlQuery &into) const {
        if (!enable_amnezia) return;
        into.addQueryItem(u"enable_amnezia"_s, u"true"_s);
        amneziaTable().write(*this, into);
    }

    void AmneziaWg::checkAmnezia(Validation::Issues &into) const {
        if (!enable_amnezia) return;
        amneziaTable().check(*this, into);
        const auto report = [&into](const QString &field, const QString &message, Validation::Severity severity = Validation::Severity::Error) {
            if (!message.isEmpty()) into.append({severity, field, message, {}});
        };
        report(u"h1"_s, amneziaHeaderOverlap({h1, h2, h3, h4}));
        if (!header_protection_key.trimmed().isEmpty()) {
            const QList<int> paddings{s1, s2, s3, s4};
            const auto tooShort = std::ranges::find_if(paddings, [](int padding) { return padding < 12; });
            if (tooShort != paddings.end()) {
                report(u"header_protection_key"_s, ValidationText::tr("Header protection needs S1 to S4 of at least 12 each; S%1 is %2.")
                                                       .arg(tooShort - paddings.begin() + 1).arg(*tooShort));
            }
        }
        if (jmin > jmax) report(u"jmin"_s, ValidationText::tr("Jmin is larger than Jmax, so every junk packet will be Jmin bytes."), Validation::Severity::Warning);
    }

    // The server never reads these packets, so random bytes do as well as a counter.
    void AmneziaWg::replaceCounterTags(const QString &prefix) {
        if (!enable_amnezia || !ParseDiag::Active()) return;
        const auto patterns = signatures();
        for (qsizetype i = 0; i < patterns.size(); ++i) {
            if (!patterns[i]->contains(amneziaCounterTag())) continue;
            patterns[i]->replace(amneziaCounterTag(), u"<r 4>"_s);
            ParseDiag::Warn(prefix + u'i' + QString::number(i + 1),
                            ValidationText::tr("The <c> counter tag became <r 4>, four random bytes: the core has no counter, and the server does not check these packets."));
        }
    }

    QString AmneziaWg::signatureProblem(const QString &pattern) {
        return amneziaPattern(QString(pattern).replace(amneziaCounterTag(), u"<r 4>"_s));
    }
} // namespace Configs
