// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Dialogs.h"

#include <QApplication>
#include <QBackingStore>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <chrono>

#include "include/base/App.h"
#include "include/base/Log.h"

#ifdef Q_OS_WIN
#include "include/sys/windows/guihelper.h"
#endif
#ifdef Q_OS_MACOS
#include <ApplicationServices/ApplicationServices.h>
#endif

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace {
    std::atomic_int dialogsWithoutWindows = 0;

    // True when there is no window to show the dialog in; the log then says what the user would have seen.
    bool noWindows(const char *kind, const QString &title, const QString &text, const char *answer) {
        if (IsGuiApp()) return false;
        LogHeadlessDialog(QString::fromLatin1(kind), title, text, QString::fromLatin1(answer));
        return true;
    }

#ifdef Q_OS_MACOS
    void showInDock(bool shown) {
        ProcessSerialNumber self = {0, kCurrentProcess};
        TransformProcessType(&self, shown ? kProcessTransformToForegroundApplication : kProcessTransformToUIElementApplication);
    }
#endif

    // Frees the picture of a window that stays hidden. Elsewhere it frees nothing, and on Wayland it costs time at every show.
    void freePictureLater(QWidget *window) {
        static const bool useful = QStringList{u"windows"_s, u"xcb"_s}.contains(QGuiApplication::platformName());
        if (!useful) return;
        const auto name = u"freeHiddenPicture"_s;
        auto *timer = window->findChild<QTimer *>(name, Qt::FindDirectChildrenOnly);
        if (timer == nullptr) {
            timer = new QTimer(window);
            timer->setObjectName(name);
            timer->setSingleShot(true);
            timer->setInterval(30s);
            QObject::connect(timer, &QTimer::timeout, window, [window] {
                // Visible includes minimized, and such a window comes back without being painted again.
                if (auto *picture = window->backingStore(); picture != nullptr && !window->isVisible()) picture->resize({1, 1});
            });
        }
        timer->start();
    }
}

bool IsGuiApp() {
    return qobject_cast<QApplication *>(QCoreApplication::instance()) != nullptr;
}

int HeadlessDialogCount() {
    return dialogsWithoutWindows;
}

void LogHeadlessDialog(const QString &kind, const QString &title, const QString &text, const QString &answer) {
    ++dialogsWithoutWindows;
    auto line = text;
    line.replace(u"\r\n"_s, u" | "_s).replace(u'\n', u" | "_s).replace(u'\r', u" | "_s).truncate(2000);
    LOG_WARN(u"HEADLESS-DIALOG kind=%1 title=\"%2\" text=\"%3\" default=%4"_s.arg(kind, title, line, answer));
}

QWidget *GetMessageBoxParent() {
    if (noWindows("GetMessageBoxParent", {}, {}, "nullptr")) return nullptr;
    auto *window = QApplication::activeWindow();
    // Not a message box: closing it would destroy this one while its caller still waits for an answer.
    while (qobject_cast<QMessageBox *>(window) != nullptr) {
        auto *parent = window->parentWidget();
        window = parent != nullptr ? parent->window() : nullptr;
    }
    if (window == nullptr && mainwindow != nullptr && mainwindow->isVisible()) return mainwindow;
    return window;
}

int MessageBoxWarning(const QString &title, const QString &text) {
    if (noWindows("MessageBoxWarning", title, text, "Ok")) return QMessageBox::Ok;
    return QMessageBox::warning(GetMessageBoxParent(), title, text);
}

int MessageBoxInfo(const QString &title, const QString &text) {
    if (noWindows("MessageBoxInfo", title, text, "Ok")) return QMessageBox::Ok;
    return QMessageBox::information(GetMessageBoxParent(), title, text);
}

int MessageBoxCheck(const QString &title, const QString &text, const QString &checkBoxText, bool &isChecked) {
    if (noWindows("MessageBoxCheck", title, text, "Cancel")) return QMessageBox::Cancel;
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Ok | QMessageBox::Cancel, GetMessageBoxParent());
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Ok);
    auto *check = new QCheckBox(checkBoxText);
    check->setChecked(isChecked);
    box.setCheckBox(check);
    const int answer = box.exec();
    isChecked = check->isChecked();
    return answer;
}

void MessageBoxScrollable(const QString &title, const QString &text) {
    if (noWindows("MessageBoxScrollable", title, text, "none")) return;
    QDialog dialog(GetMessageBoxParent());
    dialog.setWindowTitle(title);
    dialog.resize(480, 420);
    auto *view = new QPlainTextEdit(text);
    view->setReadOnly(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    auto *rows = new QVBoxLayout(&dialog);
    rows->addWidget(view);
    rows->addWidget(buttons);
    dialog.exec();
}

void ShowPassiveWarning(const QString &title, const QString &text) {
    if (noWindows("ShowPassiveWarning", title, text, "none")) return;
    static QPointer<QMessageBox> open;
    if (open.isNull()) {
        open = new QMessageBox(QMessageBox::Warning, title, text, QMessageBox::Ok, GetMessageBoxParent());
        open->setTextFormat(Qt::PlainText); // the text quotes other programs, and "<...>" in it is not HTML
        open->setAttribute(Qt::WA_DeleteOnClose);
        open->setModal(false);
        open->show();
        return;
    }
    open->setWindowTitle(title);
    open->setText(text);
    open->raise();
}

void ActivateWindow(QWidget *window) {
    if (!IsGuiApp()) return;
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
#if defined(Q_OS_WIN)
    Windows_QWidget_SetForegroundWindow(window);
#elif defined(Q_OS_MACOS)
    showInDock(true);
#endif
    window->raise();
    window->activateWindow();
}

void HideWindow(QWidget *window) {
    if (!IsGuiApp()) return;
    window->hide();
#ifdef Q_OS_MACOS
    showInDock(false);
#endif
    freePictureLater(window);
}

bool isDarkMode() {
    if (!IsGuiApp()) return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    const auto palette = QApplication::style()->standardPalette();
    return palette.window().color().lightness() < palette.windowText().color().lightness();
#endif
}

QStringList LogFontFamilies(const QString &preferred) {
    QStringList families{preferred.trimmed(), u"Consolas"_s, u"Menlo"_s, u"SF Mono"_s, u"DejaVu Sans Mono"_s, u"Noto Sans Mono"_s,
                         u"Ubuntu Mono"_s, u"monospace"_s};
    families.removeAll(QString());
    families.removeDuplicates();
    return families;
}

QString ResolveLogFontFamily(const QString &preferred) {
    const auto families = LogFontFamilies(preferred);
    if (noWindows("ResolveLogFontFamily", {}, {}, "the first one")) return families.constFirst();
    for (const auto &family : families) {
        if (QFontDatabase::hasFamily(family)) return family;
    }
    QFont any(families.constLast());
    any.setStyleHint(QFont::Monospace);
    return QFontInfo(any).family();
}
