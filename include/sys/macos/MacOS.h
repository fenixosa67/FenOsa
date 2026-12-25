// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

class QColor;

// Runs the programs as root after the window of macOS has asked for an administrator's password, once for all of them. Each command
// is the full path of a program and its arguments; what the programs answer is not known. Waits for the user, so it does not belong
// on the main thread. Returns 0, Mac_AdministratorDeclined or the OSStatus of a failure.
inline constexpr int Mac_AdministratorDeclined = -1;
int Mac_RunAsAdministrator(const QString &why, const QList<QStringList> &commands);

// view is the winId() of a window. The title is no longer painted; the Dock, Mission Control and VoiceOver still know it.
void Mac_HideWindowTitle(quintptr view);
void Mac_SetTitleBarBackground(quintptr view, const QColor &background);

// System Settings, Accessibility, "Reduce motion".
bool Mac_ReduceMotion();

class QIcon;
QIcon Mac_ProgramIcon(const QString &path);
