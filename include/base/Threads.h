// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <functional>

class QObject;

// `wait` keeps the calling thread's own events running until the work is done.

// At once when already on the main thread.
void runOnUiThread(const std::function<void()> &work, bool wait = false);
// On the thread of `target`, or on `target` itself when it is a QThread; that may start later. Always queued, in call order.
void runOnThread(const std::function<void()> &work, QObject *target, bool wait = false);
void runOnNewThread(const std::function<void()> &work);

// On the thread of the caller; nothing happens once `owner` is gone.
void setTimeout(const std::function<void()> &work, QObject *owner, int milliseconds = 0);
