// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Quit.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QMessageBox>
#include <QPointer>
#include <QShortcut>

namespace Fenosa {
    namespace {
        constexpr auto kShortcutName = "fenosaQuitKey";

        bool takesQuitKey(const QWidget *window) {
            switch (window->windowType()) {
                case Qt::Popup:
                case Qt::ToolTip:
                case Qt::SplashScreen:
                    return false;
                default:
                    return true;
            }
        }

        QDialog *topmostDialog(const QList<QPointer<QWidget>> &skipped) {
            const auto fits = [&skipped](QWidget *widget) {
                return widget != nullptr && widget->isVisible() && !skipped.contains(widget);
            };
            if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()); fits(modal)) return modal;
            QDialog *found = nullptr;
            for (auto *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QDialog *>(widget);
                if (!fits(dialog)) continue;
                // A dialog opened from another one goes before it.
                if (found == nullptr || found->isAncestorOf(dialog) || (dialog->isModal() && !found->isModal())) found = dialog;
            }
            return found;
        }
    } // namespace

    QuitKey::QuitKey(QObject *parent) : QObject(parent) {
        qApp->installEventFilter(this);
    }

    bool QuitKey::eventFilter(QObject *watched, QEvent *event) {
        if (event->type() == QEvent::Show && watched->isWidgetType()) {
            auto *window = static_cast<QWidget *>(watched);
            if (window->isWindow() && takesQuitKey(window) &&
                window->findChild<QShortcut *>(kShortcutName, Qt::FindDirectChildrenOnly) == nullptr) {
                // Qt::ControlModifier is Cmd on macOS. QKeySequence::Quit has no binding on Windows.
                auto *shortcut = new QShortcut(QKeySequence(Qt::ControlModifier | Qt::Key_Q), window);
                shortcut->setObjectName(kShortcutName);
                shortcut->setContext(Qt::WindowShortcut);
                shortcut->setAutoRepeat(false);
                connect(shortcut, &QShortcut::activated, this, &QuitKey::pressed);
                connect(shortcut, &QShortcut::activatedAmbiguously, this, &QuitKey::pressed);
            }
        }
        return QObject::eventFilter(watched, event);
    }

    bool closeDialogs() {
        QList<QPointer<QWidget>> skipped;
        while (QPointer<QDialog> dialog = topmostDialog(skipped)) {
            dialog->close();
            if (dialog.isNull() || !dialog->isVisible()) continue;
            if (qobject_cast<QMessageBox *>(dialog.data()) == nullptr) return false;
            skipped.append(dialog.data());
        }
        return true;
    }
} // namespace Fenosa
