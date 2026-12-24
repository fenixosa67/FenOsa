// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>
#include <functional>

class QWidget;

namespace Fenosa {
    // The system's own dialogs, without waiting for them. Nothing is called when the user cancels.
    // kinds: as QFileDialog wants them, such as "Картинки (*.png *.jpg);;Все файлы (*)".
    void chooseFiles(QWidget *parent, const QString &title, const QString &kinds, bool several,
                     std::function<void(const QStringList &files)> chosen, const QString &folder = {});
    void chooseNewFile(QWidget *parent, const QString &title, const QString &kinds, const QString &suggested,
                       std::function<void(const QString &file)> chosen);
} // namespace Fenosa
