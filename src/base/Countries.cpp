// FenOsa · 2026-12-23 · GPL-3.0
#include "include/base/Countries.h"

#include <QHash>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace Countries {
    namespace {
        // "Bosnia & Herzegovina" and "bosnia and herzegovina" are one name, and so are "St. Lucia" and "Saint Lucia".
        QString key(const QString &name) {
            QString result, word;
            const auto finish = [&] {
                if (word == "st"_L1) word = u"saint"_s;
                if (word != "and"_L1 && word != "the"_L1 && word != "of"_L1) result += word;
                word.clear();
            };
            for (const QChar c : name.normalized(QString::NormalizationForm_D).toLower()) {
                if (c.isLetter()) word += c;
                else if (!c.isMark() && c != u'\'' && c != u'’') finish(); // an accent or an apostrophe is inside a word
            }
            finish();
            return result;
        }

        // Names in use that Qt does not give: official and former ones, and those with the words in another order.
        constexpr struct {
            const char *code, *name;
        } otherNames[] = {
            {"AN", "Netherlands Antilles"},
            {"BN", "Brunei Darussalam"},
            {"BO", "Bolivia, Plurinational State"},
            {"CD", "Congo, Democratic Republic"},
            {"CD", "Democratic Republic Congo"},
            {"CD", "DR Congo"},
            {"CG", "Congo"},
            {"CG", "Republic Congo"},
            {"CI", "Ivory Coast"},
            {"CZ", "Czech Republic"},
            {"FK", "Falkland Islands (Malvinas)"},
            {"FM", "Micronesia, Federated States"},
            {"GB", "Great Britain"},
            {"GB", "United Kingdom Great Britain and Northern Ireland"},
            {"GS", "South Georgia And Sandwich Isl."},
            {"HK", "Hong Kong"},
            {"HM", "Heard Island & Mcdonald Islands"},
            {"IR", "Iran, Islamic Republic"},
            {"KR", "Korea"},
            {"KR", "Korea, Republic"},
            {"KR", "Republic Korea"},
            {"LA", "Lao Peoples Democratic Republic"},
            {"LY", "Libyan Arab Jamahiriya"},
            {"MD", "Moldova, Republic"},
            {"MK", "Macedonia"},
            {"MM", "Burma"},
            {"MM", "Myanmar"},
            {"MO", "Macao"},
            {"MO", "Macau"},
            {"PN", "Pitcairn"},
            {"PS", "Palestine"},
            {"PS", "Palestinian Territory, Occupied"},
            {"RU", "Russian Federation"},
            {"SY", "Syrian Arab Republic"},
            {"SZ", "Swaziland"},
            {"TR", "Turkey"},
            {"TW", "Taiwan, Province China"},
            {"TZ", "Tanzania, United Republic"},
            {"UM", "United States Minor Outlying Islands"},
            {"UM", "United States Outlying Islands"},
            {"US", "United States America"},
            {"US", "USA"},
            {"VA", "Holy See (Vatican City State)"},
            {"VE", "Venezuela, Bolivarian Republic"},
            {"VG", "Virgin Islands, British"},
            {"VI", "Virgin Islands, U.S."},
            {"VN", "Viet Nam"},
        };
    }

    QString CodeOf(const QString &name) {
        static const auto codes = [] {
            QHash<QString, QString> result;
            for (int id = QLocale::AnyTerritory + 1; id <= QLocale::LastTerritory; ++id) {
                const auto territory = static_cast<QLocale::Territory>(id);
                if (const auto code = QLocale::territoryToCode(territory); code.size() == 2) result.insert(key(QLocale::territoryToString(territory)), code);
            }
            for (const auto &[code, other] : otherNames) result.insert(key(QString::fromLatin1(other)), QString::fromLatin1(code));
            return result;
        }();
        return codes.value(key(name));
    }

    QString NameOf(const QString &code) {
        const auto territory = QLocale::codeToTerritory(code.trimmed().toUpper());
        return code.trimmed().size() != 2 || territory == QLocale::AnyTerritory ? QString() : QLocale::territoryToString(territory);
    }

    QString FlagOf(const QString &code) {
        QString flag;
        for (const QChar c : code.trimmed().toUpper()) {
            if (c < u'A' || c > u'Z') return {};
            flag += QString::fromUcs4(std::u32string(1, 0x1F1E6 + (c.unicode() - u'A')).c_str());
        }
        return code.trimmed().size() == 2 ? flag : QString();
    }
}
