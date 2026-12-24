// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

class QWidget;

// False without windows (headless) and before the application object exists. Then nothing below shows anything: a box that
// would have waited for an answer is written to the log, counted, and takes its safe answer.
bool IsGuiApp();
int HeadlessDialogCount(); // should stay 0
// For a dialog of your own: call it instead of showing one. `answer` is what you go on with.
void LogHeadlessDialog(const QString &kind, const QString &title, const QString &text, const QString &answer);

QWidget *GetMessageBoxParent();

int MessageBoxWarning(const QString &title, const QString &text);
int MessageBoxInfo(const QString &title, const QString &text);
int MessageBoxCheck(const QString &title, const QString &text, const QString &checkBoxText, bool &isChecked); // Ok or Cancel
void MessageBoxScrollable(const QString &title, const QString &text);
// Does not wait. A second one while the first is open replaces its text, so a repeating failure never piles windows up.
void ShowPassiveWarning(const QString &title, const QString &text);

void ActivateWindow(QWidget *window);
void HideWindow(QWidget *window);
bool isDarkMode();

QStringList LogFontFamilies(const QString &preferred);
QString ResolveLogFontFamily(const QString &preferred); // the first of them this computer has
