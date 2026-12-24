// FenOsa · 2026-12-23 · GPL-3.0
#include "Common.h"

#include <QSet>

#include <array>
#include <string>
#include <string_view>
#include <vector>

using namespace Qt::StringLiterals;

// The core compiles patterns with Go's regexp package, and its language is not that of QRegularExpression: no look-around, no back references,
// at most 1000 repetitions, other names of character classes. So this reads a pattern the way regexp/syntax does with the flags of
// regexp.Compile, without building anything of it. Not repeated here: the limits on nesting (1000 levels) and on the size of the program.
namespace Validation {
    using namespace Detail;

    namespace {
        // Unicode's scripts, categories and the long names of those, as of Go 1.27; compared without case, spaces, "-" and "_".
        bool isGoProperty(std::u32string_view text) {
            static const auto known = [] {
                const auto names =
                    u"any assigned ascii "
                    u"c cc cf cn co cs l lc ll lm lo lt lu m mc me mn n nd nl no p pc pd pe pf pi po ps s sc sk sm so z zl zp zs "
                    u"casedletter closepunctuation cntrl combiningmark connectorpunctuation control currencysymbol dashpunctuation "
                    u"decimalnumber digit enclosingmark finalpunctuation format initialpunctuation letter letternumber lineseparator "
                    u"lowercaseletter mark mathsymbol modifierletter modifiersymbol nonspacingmark number openpunctuation other otherletter "
                    u"othernumber otherpunctuation othersymbol paragraphseparator privateuse punct punctuation separator spaceseparator "
                    u"spacingmark surrogate symbol titlecaseletter unassigned uppercaseletter "
                    u"adlam ahom anatolianhieroglyphs arabic armenian avestan balinese bamum bassavah batak bengali beriaerfe bhaiksuki bopomofo "
                    u"brahmi braille buginese buhid canadianaboriginal carian caucasianalbanian chakma cham cherokee chorasmian common coptic "
                    u"cuneiform cypriot cyprominoan cyrillic deseret devanagari divesakuru dogra duployan egyptianhieroglyphs elbasan elymaic "
                    u"ethiopic garay georgian glagolitic gothic grantha greek gujarati gunjalagondi gurmukhi gurungkhema han hangul "
                    u"hanifirohingya hanunoo hatran hebrew hiragana imperialaramaic inherited inscriptionalpahlavi inscriptionalparthian "
                    u"javanese kaithi kannada katakana kawi kayahli kharoshthi khitansmallscript khmer khojki khudawadi kiratrai lao latin "
                    u"lepcha limbu lineara linearb lisu lycian lydian mahajani makasar malayalam mandaic manichaean marchen masaramgondi "
                    u"medefaidrin meeteimayek mendekikakui meroiticcursive meroitichieroglyphs miao modi mongolian mro multani myanmar "
                    u"nabataean nagmundari nandinagari newtailue newa nko nushu nyiakengpuachuehmong ogham olchiki olonal oldhungarian olditalic "
                    u"oldnortharabian oldpermic oldpersian oldsogdian oldsoutharabian oldturkic olduyghur oriya osage osmanya pahawhhmong "
                    u"palmyrene paucinhau phagspa phoenician psalterpahlavi rejang runic samaritan saurashtra sharada shavian siddham sidetic "
                    u"signwriting sinhala sogdian sorasompeng soyombo sundanese sunuwar sylotinagri syriac tagalog tagbanwa taile taitham "
                    u"taiviet taiyo takri tamil tangsa tangut telugu thaana thai tibetan tifinagh tirhuta todhri tolongsiki toto tulutigalari "
                    u"ugaritic vai vithkuqi wancho warangciti yezidi yi zanabazarsquare"_s.split(u' ');
                return QSet<QString>(names.begin(), names.end());
            }();
            if (text.starts_with(U'^')) text.remove_prefix(1);
            QString name;
            for (const auto c : text) {
                if (c == U'_' || c == U'-' || c == U' ') continue;
                if (!isLetterOrDigit(c)) return false;
                name += QChar(static_cast<char16_t>(c)).toLower();
            }
            return known.contains(name);
        }

        struct Refusal {
            enum Kind { Mistake, NotInGo, TooManyRepeats } kind;
            QString token;
        };

        class GoPattern {
        public:
            explicit GoPattern(const QString &pattern) : m_owner(pattern.toStdU32String()), m_text(m_owner) {}

            // Throws a Refusal.
            void read() {
                qsizetype lastRepeat = -1; // where the repetition right before this place begins
                while (!atEnd()) {
                    const auto begin = m_at;
                    qsizetype repeat = -1;
                    switch (const auto c = m_text[m_at++]) {
                        case U'(': open(begin); break;
                        case U')': close(begin); break;
                        case U'|': m_groups.back().alternative(); break;
                        case U'[': characterClass(begin); break;
                        case U'\\': escape(begin); break;
                        case U'*':
                        case U'+':
                        case U'?':
                        case U'{': {
                            int count = 1;
                            if (c == U'{' && !counts(begin, count)) {
                                m_groups.back().operand(); // an ordinary brace
                                break;
                            }
                            skip(U'?');
                            if (lastRepeat >= 0) refuse(Refusal::NotInGo, lastRepeat);
                            if (!m_groups.back().hasOperand()) refuse(Refusal::Mistake, begin);
                            if (!m_groups.back().repeat(count)) refuse(Refusal::TooManyRepeats, begin);
                            repeat = begin;
                            break;
                        }
                        default: m_groups.back().operand();
                    }
                    lastRepeat = repeat;
                }
                if (m_groups.size() > 1) refuse(Refusal::Mistake, 0);
            }

        private:
            // What a repetition would apply to, and how many copies of its innermost part there are already.
            class Group {
            public:
                void operand(int copies = 1) {
                    m_most = std::max(m_most, m_last);
                    m_last = copies;
                }

                void alternative() { operand(0); }
                bool hasOperand() const { return m_last > 0; }
                int copies() const { return std::max({m_most, m_last, 1}); }

                bool repeat(int count) {
                    m_last = count == 0 ? 1 : m_last * count;
                    return m_last <= 1000;
                }

            private:
                int m_last = 0, m_most = 0;
            };

            [[noreturn]] void refuse(Refusal::Kind kind, qsizetype begin) const {
                const auto token = m_text.substr(begin, m_at - begin);
                throw Refusal{kind, QString::fromUcs4(token.data(), static_cast<qsizetype>(token.size()))};
            }

            bool atEnd() const { return m_at >= size(); }
            qsizetype size() const { return static_cast<qsizetype>(m_text.size()); }
            bool startsWith(std::u32string_view text) const { return m_text.substr(m_at).starts_with(text); }

            bool nextIs(std::u32string_view any) const { return !atEnd() && any.find(m_text[m_at]) != any.npos; }

            bool skip(char32_t c) {
                const bool found = !atEnd() && m_text[m_at] == c;
                m_at += found;
                return found;
            }

            // Up to and with `end`, which is not part of the answer.
            std::optional<std::u32string_view> upTo(std::u32string_view end) {
                const auto found = m_text.find(end, m_at);
                if (found == m_text.npos) return std::nullopt;
                const auto text = m_text.substr(m_at, found - m_at);
                m_at = static_cast<qsizetype>(found + end.size());
                return text;
            }

            // After "(".
            void open(qsizetype begin) {
                if (!skip(U'?')) {
                    m_groups.emplace_back();
                    return;
                }
                if (startsWith(U"<=") || startsWith(U"<!")) {
                    m_at += 2;
                    refuse(Refusal::NotInGo, begin);
                }
                if (startsWith(U"<") || startsWith(U"P<")) {
                    m_at += startsWith(U"P") ? 2 : 1;
                    const auto name = upTo(U">");
                    if (!name) refuse(Refusal::Mistake, begin);
                    const bool good = !name->empty() && std::ranges::all_of(*name, [](char32_t c) { return isLetterOrDigit(c) || c == U'_'; });
                    if (!good) refuse(Refusal::NotInGo, begin);
                    m_groups.emplace_back();
                    return;
                }
                // Flags: "(?i)" sets them, "(?i:" also opens a group, "(?-i)" takes them away.
                bool negated = false, any = false;
                while (!atEnd()) {
                    const auto c = m_text[m_at++];
                    if (c == U'i' || c == U'm' || c == U's' || c == U'U') {
                        any = true;
                    } else if (c == U'-' && !negated) {
                        negated = true;
                        any = false;
                    } else if ((c == U':' || c == U')') && (any || !negated)) {
                        if (c == U':') m_groups.emplace_back();
                        return;
                    } else {
                        refuse(Refusal::NotInGo, begin);
                    }
                }
                refuse(Refusal::Mistake, begin);
            }

            void close(qsizetype begin) {
                if (m_groups.size() == 1) refuse(Refusal::Mistake, begin);
                const int copies = m_groups.back().copies();
                m_groups.pop_back();
                m_groups.back().operand(copies);
            }

            // After "{". Anything but {n}, {n,} and {n,m} is an ordinary brace.
            bool counts(qsizetype begin, int &count) {
                const auto number = [this]() -> std::optional<int> {
                    const auto start = m_at;
                    int value = 0;
                    for (; !atEnd() && isDigit(m_text[m_at]); ++m_at) value = std::min(value * 10 + hexValue(m_text[m_at]), 1001);
                    const auto length = m_at - start;
                    return length == 0 || (length > 1 && m_text[start] == U'0') ? std::nullopt : std::optional(value);
                };
                const auto least = number();
                auto most = least;
                bool good = least.has_value(), bounded = true;
                if (good && skip(U',')) {
                    bounded = !startsWith(U"}");
                    if (bounded) most = number();
                    good = most.has_value();
                }
                if (!good || !skip(U'}')) {
                    m_at = begin + 1;
                    return false;
                }
                if (*least > 1000 || *most > 1000) refuse(Refusal::TooManyRepeats, begin);
                if (*least > *most) refuse(Refusal::Mistake, begin);
                count = bounded ? *most : std::max(*least, 1);
                return true;
            }

            // After "\", outside a class.
            void escape(qsizetype begin) {
                if (skip(U'Q')) { // up to "\E" everything stands for itself
                    const auto start = m_at;
                    const auto text = upTo(U"\\E");
                    if (!text) m_at = size();
                    if (text ? !text->empty() : m_at > start) m_groups.back().operand();
                    return;
                }
                if (!skip(U'A') && !skip(U'b') && !skip(U'B') && !skip(U'z') && !classEscape(begin)) character(begin);
                m_groups.back().operand();
            }

            // After "\": \d and \p{Greek}, inside a class and outside.
            bool classEscape(qsizetype begin) {
                if (nextIs(U"dDsSwW")) {
                    ++m_at;
                    return true;
                }
                if (!skip(U'p') && !skip(U'P')) return false;
                if (atEnd()) refuse(Refusal::Mistake, begin);
                const bool braces = skip(U'{');
                const auto name = braces ? upTo(U"}") : std::optional(m_text.substr(m_at++, 1));
                if (!name) refuse(Refusal::Mistake, begin);
                if (!isGoProperty(*name)) refuse(Refusal::NotInGo, begin);
                return true;
            }

            // After "\": one character.
            char32_t character(qsizetype begin) {
                if (atEnd()) refuse(Refusal::Mistake, begin);
                const auto octal = [this] { return nextIs(U"01234567"); };
                const auto c = m_text[m_at++];
                if (c < 0x80 && !isLetterOrDigit(c)) return c;
                if (c == U'0' || (c >= U'1' && c <= U'7' && octal())) { // \1 alone would be a back reference
                    auto value = c - U'0';
                    for (int i = 0; i < 2 && octal(); ++i) value = value * 8 + (m_text[m_at++] - U'0');
                    return value;
                }
                if (c == U'x') return hexadecimal(begin);
                constexpr std::u32string_view names = U"afnrtv", values = U"\a\f\n\r\t\v";
                const auto known = names.find(c);
                if (known == names.npos) refuse(Refusal::NotInGo, begin);
                return values[known];
            }

            char32_t hexadecimal(qsizetype begin) {
                const auto braces = skip(U'{');
                const auto digits = braces ? upTo(U"}").value_or(std::u32string_view()) : m_text.substr(m_at, 2);
                if (!braces) m_at = std::min(m_at + 2, size());
                char32_t value = 0;
                bool good = braces ? !digits.empty() : digits.size() == 2;
                for (const auto digit : digits) {
                    good = good && hexValue(digit) >= 0;
                    if (good) value = value * 16 + static_cast<char32_t>(hexValue(digit));
                    good = good && value <= 0x10FFFF;
                }
                if (!good) refuse(Refusal::NotInGo, begin);
                return value;
            }

            // After "[".
            void characterClass(qsizetype begin) {
                constexpr std::array posix = {U"alnum", U"alpha", U"ascii", U"blank", U"cntrl", U"digit", U"graph",
                                              U"lower", U"print", U"punct", U"space", U"upper", U"word",  U"xdigit"};
                const auto one = [&, this](qsizetype from) {
                    if (atEnd()) refuse(Refusal::Mistake, begin);
                    const auto c = m_text[m_at++];
                    return c == U'\\' ? character(from) : c;
                };
                skip(U'^');
                const auto first = m_at;
                while (m_at == first || !skip(U']')) { // a "]" at the beginning stands for itself
                    const auto from = m_at;
                    if (startsWith(U"[:")) {
                        m_at += 2;
                        if (auto name = upTo(U":]")) {
                            if (name->starts_with(U'^')) name->remove_prefix(1);
                            if (std::ranges::find(posix, *name) == posix.end()) refuse(Refusal::NotInGo, from);
                            continue;
                        }
                        m_at = from;
                    }
                    if (skip(U'\\')) {
                        if (classEscape(from)) continue;
                        --m_at;
                    }
                    const auto low = one(from);
                    if (!startsWith(U"-") || m_at + 1 >= size() || m_text[m_at + 1] == U']') continue;
                    ++m_at;
                    if (one(m_at) < low) refuse(Refusal::Mistake, from);
                }
                m_groups.back().operand();
            }

            std::u32string m_owner;
            std::u32string_view m_text;
            qsizetype m_at = 0;
            std::vector<Group> m_groups{Group()};
        };
    }

    QString GoRegex(const QString &raw) {
        const auto pattern = raw.trimmed();
        try {
            GoPattern(pattern).read();
            return {};
        } catch (const Refusal &refusal) {
            if (refusal.kind == Refusal::TooManyRepeats) {
                return ValidationText::tr("The core's regex engine (RE2) allows at most 1000 repetitions, counting nested repeats multiplied together.");
            }
            // Of an ordinary mistake Qt says more.
            const auto mistake = refusal.kind == Refusal::Mistake ? Regex(pattern) : QString();
            return mistake.isEmpty() ? ValidationText::tr("The core's regex engine (RE2) does not support \"%1\".").arg(refusal.token) : mistake;
        }
    }
}
