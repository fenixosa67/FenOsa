// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>

namespace Fenosa {
    // What a file that the user gave us says. A picture is read for its QR codes, everything else as text.
    struct Document {
        QStringList texts;   // trimmed, none of them empty
        QString name;        // of the file, without its extension; empty for a picture, whose name says nothing
        QString problem;     // why there are no texts
        bool isPicture = false;
    };

    Document readDocument(const QString &path);

    QStringList readQrCodes(const QImage &picture);
} // namespace Fenosa
