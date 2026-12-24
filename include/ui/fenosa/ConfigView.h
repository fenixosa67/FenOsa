// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>

class QPlainTextEdit;
class QWidget;

namespace Fenosa {
    // Shows JSON in colours that follow the theme. Read only.
    QPlainTextEdit *makeConfigView(const QString &name, const QString &json, QWidget *parent);

    struct ConfigPart {
        QString name; // of the program that reads it
        QString json;
    };

    // The whole configuration of a server, a tab for each program, with a button that copies the tab.
    void showConfig(QWidget *window, const QString &server, const QList<ConfigPart> &parts);
} // namespace Fenosa
