// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QString>
#include <functional>

class QDialog;
class QWidget;

namespace Fenosa {
    // Names the dialog #fenosaDialog and keeps it in the current theme.
    void dressDialog(QDialog *dialog);
    // A question without a nested event loop: exactly one of the two callbacks runs, while parent lives.
    void ask(QWidget *parent, const QString &title, const QString &text, const QString &action, bool danger, std::function<void()> agreed,
             std::function<void()> refused = {});
} // namespace Fenosa
