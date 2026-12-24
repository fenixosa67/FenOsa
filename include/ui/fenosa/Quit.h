// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QObject>

namespace Fenosa {
    // Ctrl+Q (Cmd+Q on macOS) in every window of the program. One application-wide shortcut is not enough: Qt switches it
    // off while its window is hidden in the tray or blocked by a dialog. So each window gets its own when it is first shown.
    class QuitKey final : public QObject {
        Q_OBJECT

    public:
        // Watches the application until destroyed.
        explicit QuitKey(QObject *parent);

    signals:
        void pressed();

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override;
    };

    // Closes the open dialogs, the topmost first. False when one stayed open because the user chose to keep editing: then
    // the program must not exit. A message box that cannot be dismissed without an answer does not count.
    bool closeDialogs();
} // namespace Fenosa
