// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QAbstractNativeEventFilter>

#include <functional>
#include <utility>

// Notices that the Windows session ends, or that an installer closes the program to replace its files. Once the message has been
// answered the process may be gone at any moment, so finish does its work before that.
class SessionEndFilter : public QAbstractNativeEventFilter {
public:
    explicit SessionEndFilter(std::function<void()> finish) : m_finish(std::move(finish)) {}

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    std::function<void()> m_finish;
};
