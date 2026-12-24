// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Documents.h"

#include "3rdparty/QrDecoder.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QStringConverter>
#include <algorithm>
#include <optional>

namespace Fenosa {
    namespace {
        constexpr qint64 kLargest = 50 * 1024 * 1024;

        // Nothing for bytes that are not text. A byte order mark names the encoding and does not become a part of the text.
        std::optional<QString> decode(const QByteArray &bytes) {
            if (const auto marked = QStringConverter::encodingForData(bytes)) {
                QStringDecoder decoder(*marked);
                const QString text = decoder(bytes);
                if (decoder.hasError()) return std::nullopt;
                return text;
            }
            const auto start = QByteArrayView(bytes).first(std::min<qsizetype>(bytes.size(), 8192));
            const auto isStrange = [](char c) {
                const auto code = static_cast<unsigned char>(c);
                return code < 0x20 && !(code >= '\t' && code <= '\r') && code != 0x1B;
            };
            if (start.contains('\0')) return std::nullopt;
            if (std::ranges::count_if(start, isStrange) * 20 > start.size()) return std::nullopt;
            return QString::fromUtf8(bytes);
        }
    }

    QStringList readQrCodes(const QImage &picture) {
        QStringList texts;
        if (picture.isNull()) return texts;
        for (const auto &code : QrDecoder().decode(picture.convertToFormat(QImage::Format_Grayscale8))) {
            if (const auto text = code.trimmed(); !text.isEmpty() && !texts.contains(text)) texts.append(text);
        }
        return texts;
    }

    Document readDocument(const QString &path) {
        Document document;
        const QFileInfo info(path);
        const auto fail = [&](const QString &why) {
            document.problem = QStringLiteral("%1: %2").arg(info.fileName(), why);
            return document;
        };
        QFile file(path);
        if (!info.isFile() || !file.open(QIODevice::ReadOnly)) return fail(QObject::tr("не открывается"));
        if (file.size() > kLargest) return fail(QObject::tr("больше 50 МБ"));
        auto bytes = file.readAll();

        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        reader.setDecideFormatFromContent(true); // names lie
        if (reader.canRead()) {
            document.isPicture = true;
            document.texts = readQrCodes(reader.read());
            return document.texts.isEmpty() ? fail(QObject::tr("на картинке нет QR-кода")) : document;
        }

        const auto text = decode(bytes).value_or(QString()).trimmed();
        if (text.isEmpty()) return fail(QObject::tr("в файле нет понятного текста"));
        document.texts.append(text);
        document.name = info.completeBaseName();
        return document;
    }
} // namespace Fenosa
