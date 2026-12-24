// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <functional>

enum class NoticeLevel { Info, Warning, Error };

// Something the user has to see even when it happens before there is a window to show it in.
struct Notice {
    NoticeLevel level = NoticeLevel::Warning;
    QString title;
    QString text;
};

// From any thread, at any time. Without a receiver the notice waits for one; it is in the log at once either way.
void PostNotice(const Notice &notice);

// The receiver runs on the main thread and gets the waiting notices first.
void SetNoticeSink(std::function<void(const Notice &)> receiver);
