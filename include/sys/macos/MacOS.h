// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

class QColor;

// Opens Terminal and types the command there, so that the user sees what sudo is asked to do and gives the password to the system
// alone. Returns 0 when Terminal has taken it.
int Mac_Run_Command(const QString &command);

// view is the winId() of a window. The title is no longer painted; the Dock, Mission Control and VoiceOver still know it.
void Mac_HideWindowTitle(quintptr view);
void Mac_SetTitleBarBackground(quintptr view, const QColor &background);

// System Settings, Accessibility, "Reduce motion".
bool Mac_ReduceMotion();

class QIcon;
QIcon Mac_ProgramIcon(const QString &path);
