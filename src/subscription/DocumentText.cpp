// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/DocumentText.h"

#include <algorithm>
#include <array>

namespace Subscription::Text {
    namespace {
        using namespace std::string_view_literals;

        constexpr auto noBreakSpace = "\u00A0"sv;
        constexpr auto byteOrderMark = "\uFEFF"sv;

        bool isLetterOrDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

        bool isUsualBase64(char c) { return isLetterOrDigit(c) || c == '+' || c == '/' || c == '='; }

        // Past the JSON string that starts here, or the end of the text.
        std::size_t afterString(std::string_view text, std::size_t quote) {
            for (auto at = quote + 1; at < text.size(); ++at) {
                if (text[at] == '\\') ++at;
                else if (text[at] == '"') return at + 1;
            }
            return text.size();
        }

        std::string_view withoutBlankEnd(std::string_view text) {
            while (!text.empty() && isBlank(text.back())) text.remove_suffix(1);
            return text;
        }
    }

    bool isBlank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

    std::string_view trimmed(std::string_view text) {
        const auto cutFront = [&text](std::size_t count) { text.remove_prefix(count); return count > 0; };
        while (cutFront(text.empty()                      ? 0
                        : isBlank(text.front())           ? 1
                        : text.starts_with(noBreakSpace)  ? noBreakSpace.size()
                        : text.starts_with(byteOrderMark) ? byteOrderMark.size()
                                                          : 0)) {}
        for (;;) {
            text = withoutBlankEnd(text);
            if (!text.ends_with(noBreakSpace)) return text;
            text.remove_suffix(noBreakSpace.size());
        }
    }

    void trim(QByteArray &text) {
        const auto kept = trimmed(bytes(text));
        const auto start = static_cast<qsizetype>(kept.data() - text.constData());
        text.truncate(start + static_cast<qsizetype>(kept.size()));
        text.remove(0, start);
    }

    bool startsWith(std::string_view text, std::string_view beginning) {
        return borrowed(text.substr(0, beginning.size())).compare(borrowed(beginning), Qt::CaseInsensitive) == 0;
    }

    std::optional<std::size_t> closingBracket(std::string_view text, std::size_t open) {
        int depth = 0;
        for (auto at = open; at < text.size();) {
            const char c = text[at];
            if (c == '"') {
                at = afterString(text, at);
                continue;
            }
            if (c == '{' || c == '[') ++depth;
            if ((c == '}' || c == ']') && --depth == 0) return at;
            ++at;
        }
        return {};
    }

    QByteArray withoutJsonComments(std::string_view text) {
        QByteArray result;
        result.reserve(static_cast<qsizetype>(text.size()));
        while (!text.empty()) {
            // Up to the next string or comment, whichever comes first.
            auto taken = std::min(text.find_first_of("\"/"sv), text.size());
            const auto rest = text.substr(taken);
            const bool block = rest.starts_with("/*"sv);
            if (!block && !rest.starts_with("//"sv)) {
                if (rest.starts_with('"')) taken = afterString(text, taken);
                else if (!rest.empty()) ++taken;
                result.append(text.data(), static_cast<qsizetype>(taken));
                text.remove_prefix(taken);
                continue;
            }
            result.append(text.data(), static_cast<qsizetype>(taken));
            const auto end = block ? rest.find("*/"sv, 2) : rest.find('\n');
            const auto comment = rest.substr(0, end == std::string_view::npos ? end : block ? end + 2 : end);
            for (const char c : comment) {
                const bool continuesCharacter = (static_cast<unsigned char>(c) & 0xC0) == 0x80;
                if (c == '\n' || c == '\r') result += c;
                else if (!continuesCharacter) result += ' ';
            }
            text = rest.substr(comment.size());
        }
        return result;
    }

    std::optional<std::string_view> Lines::next() {
        if (!rest) return {};
        const auto end = rest->find('\n');
        const auto line = rest->substr(0, end);
        if (end == std::string_view::npos) rest.reset();
        else rest->remove_prefix(end + 1);
        return line;
    }

    std::optional<std::string_view> Entries::next() {
        rest.remove_prefix(std::min(rest.find_first_not_of('\n'), rest.size()));
        if (rest.empty()) return {};
        if (rest.starts_with('{') || rest.starts_with('[')) {
            if (const auto close = closingBracket(rest, 0)) {
                const auto block = rest.substr(0, *close + 1);
                rest.remove_prefix(block.size());
                return block;
            }
        }
        const auto line = rest.substr(0, rest.find('\n'));
        rest.remove_prefix(line.size());
        return line;
    }

    bool isBase64(std::string_view text) { return !text.empty() && std::ranges::all_of(text, isUsualBase64); }

    bool isUrlSafeBase64(std::string_view text) {
        const auto special = [](char c) { return c == '-' || c == '_'; };
        return std::ranges::any_of(text, special) &&
               std::ranges::all_of(text, [&](char c) { return special(c) || isLetterOrDigit(c) || c == '='; });
    }

    bool isWrappedBase64(std::string_view text) {
        std::size_t width = 0;
        int count = 0;
        bool ended = false;
        for (Lines lines(text); const auto next = lines.next();) {
            const auto line = withoutBlankEnd(*next);
            if (line.empty()) continue;
            if (count++ == 0) width = line.size();
            // Only the last line may be shorter.
            if (ended || line.size() > width || !isBase64(line)) return false;
            ended = line.size() < width;
        }
        return count > 1 && width % 4 == 0;
    }

    QByteArray fromBase64(std::string_view text, QByteArray::Base64Options alphabet) {
        const auto result = QByteArray::fromBase64Encoding(borrowed(text), alphabet | QByteArray::AbortOnBase64DecodingErrors);
        return result ? result.decoded : QByteArray();
    }
}
