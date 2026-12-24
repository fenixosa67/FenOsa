// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>

#include <optional>
#include <string_view>

// Reading a document in place. A subscription may be tens of megabytes long, so its pieces are views, not copies.
namespace Subscription::Text {
    inline std::string_view bytes(const QByteArray &data) { return {data.constData(), static_cast<std::size_t>(data.size())}; }

    // The view's bytes without a copy, for the time the document lives.
    inline QByteArray borrowed(std::string_view text) { return QByteArray::fromRawData(text.data(), static_cast<qsizetype>(text.size())); }

    inline QByteArray copied(std::string_view text) { return {text.data(), static_cast<qsizetype>(text.size())}; }

    bool isBlank(char c);

    // Without blanks at the ends. No-break spaces and a byte order mark count as blanks: pasted text brings them along.
    std::string_view trimmed(std::string_view text);
    void trim(QByteArray &text);

    // In any letter case; the beginning is given in lower case.
    bool startsWith(std::string_view text, std::string_view beginning);

    // Where the bracket at this place is closed, brackets in JSON strings aside.
    std::optional<std::size_t> closingBracket(std::string_view text, std::size_t open);

    // Blanks in place of the // and /* */ comments that sing-box and Xray allow, one for each character:
    // an error found later still points at the right line and column.
    QByteArray withoutJsonComments(std::string_view text);

    // The lines one after another, empty ones too.
    class Lines {
    public:
        explicit Lines(std::string_view text) : rest(text) {}
        std::optional<std::string_view> next();

    private:
        std::optional<std::string_view> rest;
    };

    // The entries of a pasted list: a line each, but a JSON block goes on to its closing bracket.
    class Entries {
    public:
        explicit Entries(std::string_view text) : rest(text) {}
        std::optional<std::string_view> next();

    private:
        std::string_view rest;
    };

    // Whether all of it may be Base64 on one line.
    bool isBase64(std::string_view text);

    // Base64 for addresses, told from the usual one by a '-' or '_'.
    bool isUrlSafeBase64(std::string_view text);

    // One Base64 text cut into lines of equal length, as mail does it. Several texts, one per line, differ in length.
    bool isWrappedBase64(std::string_view text);

    // Empty if any character does not belong.
    QByteArray fromBase64(std::string_view text, QByteArray::Base64Options alphabet = QByteArray::Base64Encoding);
}
