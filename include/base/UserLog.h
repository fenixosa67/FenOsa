// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

#include <functional>

// The text without what a log reader must not get: share links, the paths and queries of web links, UUIDs.
QString WithoutSecrets(const QString &text);

// A line for the user's log. Any thread; never throws. Secrets are taken out first, and without a window the line goes to the file.
void LogForUser(const QString &line);
void SetUserLogSink(std::function<void(const QString &)> receiver);

// What a part without a window asks the window to do. Any thread; lost when there is no window.
enum class WindowRequest { RestartProgram, Raise };
void AskWindow(WindowRequest message, const QStringList &arguments);
void SetWindowRequestSink(std::function<void(WindowRequest, const QStringList &)> receiver);
