// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

class QString;
class QWidget;

// Brings the window to the front even when another program has the keyboard, where Windows would only flash the taskbar.
void Windows_QWidget_SetForegroundWindow(QWidget *w);

// This process runs with administrator rights.
bool Windows_IsInAdmin();

// The path as Windows itself names the file: links followed, and the case of every folder as it is on the disk. The core sees
// programs under such paths. Empty if there is no such file.
QString Windows_FinalPath(const QString &path);

// Settings, Accessibility, "Animation effects". True also when Windows does not say.
bool Windows_ClientAreaAnimation();
