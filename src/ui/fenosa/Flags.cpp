// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Widgets.h"

#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QRegularExpression>

#include <algorithm>

namespace Fenosa {
    namespace {
        // Twemoji's flags are flat rectangles, which sit well in a tile; use the bundled font on every platform.
        QString flagFamily() {
            static const QString family = [] {
                if (const QString path = ":/font/Twemoji"; QFile::exists(path)) {
                    const int id = QFontDatabase::addApplicationFont(path);
                    if (const auto families = QFontDatabase::applicationFontFamilies(id); !families.isEmpty()) return families.first();
                }
#ifdef Q_OS_MACOS
                return QStringLiteral("Apple Color Emoji");
#else
                return QString();
#endif
            }();
            return family;
        }

        QString flagOf(const char *code) {
            QString flag;
            for (const char *at = code; *at != 0; ++at) {
                flag += QChar(0xD83C);
                flag += QChar(0xDDE6 + (*at - 'A'));
            }
            return flag;
        }

        // Treat separators, emoji and server numbers as word boundaries. Index the
        // bundled Russian/English country names and provider city aliases just once.
        QStringList words(QString text) {
            static const QRegularExpression separators(QStringLiteral(R"([^\p{L}]+)"));
            return text.toLower().replace(u'ё', u'е').split(separators, Qt::SkipEmptyParts);
        }

        struct Places {
            QHash<QString, QString> names;
            QHash<QString, QString> codes;
            qsizetype maxWords = 1;

            Places() {
                QFile data(QStringLiteral(":/fenosa/places.tsv"));
                if (!data.open(QIODevice::ReadOnly)) return;
                while (!data.atEnd()) {
                    auto fields = QString::fromUtf8(data.readLine()).trimmed().split(u'\t');
                    if (fields.size() < 2) continue;
                    const auto code = fields.takeFirst();
                    const auto flag = flagOf(code.toLatin1().constData());
                    codes.insert(code, flag);
                    for (const auto &field : fields) {
                        const auto parts = words(field);
                        maxWords = std::max(maxWords, parts.size());
                        names.insert(parts.join(u' '), flag);
                    }
                }
                codes.insert(QStringLiteral("UK"), codes.value(QStringLiteral("GB")));
            }
        };
    } // namespace

    QString flagCode(const QString &flag) {
        QString code;
        for (qsizetype i = 0; i + 1 < flag.size(); i += 2) {
            const int letter = flag[i + 1].unicode() - 0xDDE6;
            if (flag[i].unicode() != 0xD83C || letter < 0 || letter > 25) return {};
            code += QChar('A' + letter);
        }
        return code;
    }

    QString flagFromName(const QString &name) {
        static const Places places;
        const auto tokens = words(name);
        for (qsizetype i = 0; i < tokens.size(); ++i) {
            QString phrase, best;
            for (qsizetype j = i; j < tokens.size() && j - i < places.maxWords; ++j) {
                if (j != i) phrase += u' ';
                phrase += tokens[j];
                const auto it = places.names.constFind(phrase);
                if (it != places.names.cend()) best = *it;
            }
            if (!best.isEmpty()) return best;
        }
        // Keep short words in ordinary text ("in", "no", "to") from matching
        // a country. Allow lowercase codes in structured tags like [de] or nl-2.
        static const QRegularExpression tags(QStringLiteral(R"((?<![\p{L}\p{N}])([a-zA-Z]{2})(?!\p{L}))"));
        auto matches = tags.globalMatch(name);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const auto code = match.captured(1);
            const auto start = match.capturedStart(1), end = match.capturedEnd(1);
            if (code != code.toUpper() && !(start > 0 && name[start - 1] == u'[') &&
                !(start == 0 && (end == name.size() || name[end].isDigit() || name[end] == u'-' || name[end] == u'_'))) continue;
            const auto it = places.codes.constFind(code.toUpper());
            if (it != places.codes.cend()) return *it;
        }
        return {};
    }

    void drawFlag(QPainter &p, const QString &flag, const QRectF &rect) {
        const auto &c = colors();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const QString code = flagCode(flag);
        const qreal radius = rect.height() * 0.24;
        QPainterPath tile;
        tile.addRoundedRect(rect, radius, radius);
        if (code.isEmpty() || flagFamily().isEmpty()) {
            p.fillPath(tile, c.raised);
            drawGlyph(p, Glyph::Globe, QRectF(rect.center().x() - 8, rect.center().y() - 8, 16, 16), c.faint, 1.5);
            p.restore();
            return;
        }
        // A colour glyph costs far more to draw than a pixmap, and a list repaints often.
        const qreal ratio = p.device()->devicePixelRatioF();
        static QHash<QString, QPixmap> cache;
        const QString key = QStringLiteral("%1:%2:%3").arg(code).arg(rect.height()).arg(ratio);
        auto it = cache.constFind(key);
        if (it == cache.cend()) {
            if (cache.size() > 256) cache.clear();
            QFont f(flagFamily());
            f.setPixelSize(200);
            const QRectF ink = QFontMetricsF(f).tightBoundingRect(flag);
            QImage image(256, 256, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter q(&image);
            q.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
            q.setFont(f);
            q.setPen(Qt::black);
            q.drawText(QPointF(20 - ink.x(), 40 - ink.y()), flag);
            q.end();
            // The font's own metrics are generous; crop to what was drawn.
            int left = 256, right = -1, top = 256, bottom = -1;
            for (int y = 0; y < 256; ++y) {
                const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                for (int x = 0; x < 256; ++x) {
                    if (qAlpha(line[x]) < 128) continue;
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
            }
            const QImage flat = right > left ? image.copy(left + 1, top + 1, right - left - 1, bottom - top - 1) : image;
            const QSize size = (rect.size() * ratio).toSize();
            QPixmap pixmap = QPixmap::fromImage(flat.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            pixmap.setDevicePixelRatio(ratio);
            it = cache.insert(key, pixmap);
        }
        p.setClipPath(tile);
        p.drawPixmap(rect.topLeft(), *it);
        p.setClipping(false);
        // Keeps white flags from melting into the card.
        p.setPen(QPen(alpha(c.dark ? QColor(Qt::white) : QColor(Qt::black), 0.12), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        p.restore();
    }
} // namespace Fenosa
