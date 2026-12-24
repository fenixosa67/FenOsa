// FenOsa · 2026-12-23 · GPL-3.0
#include "include/base/Notice.h"

#include "include/base/Log.h"

#include <QCoreApplication>
#include <QList>

#include <memory>
#include <mutex>
#include <utility>

using namespace Qt::StringLiterals;

namespace {
    using Receiver = std::function<void(const Notice &)>;

    constexpr qsizetype mostWaiting = 32; // then the oldest one goes; it is still in the log

    std::mutex lock;
    std::shared_ptr<const Receiver> receiver;
    QList<Notice> waiting;

    // Everything goes through the queue, so notices from several threads and those that waited all arrive in their order.
    void deliver() {
        while (true) {
            Notice next;
            std::shared_ptr<const Receiver> to;
            {
                const std::lock_guard hold(lock);
                if (receiver == nullptr || waiting.isEmpty()) return;
                next = waiting.takeFirst();
                to = receiver;
            }
            (*to)(next); // may show a window, and may post again
        }
    }

    void deliverSoon() {
        if (auto *app = QCoreApplication::instance()) QMetaObject::invokeMethod(app, &deliver, Qt::QueuedConnection);
    }
}

void PostNotice(const Notice &notice) {
    const auto line = u"notice: %1: %2"_s.arg(notice.title, notice.text);
    switch (notice.level) {
        case NoticeLevel::Info: LOG_INFO(line); break;
        case NoticeLevel::Warning: LOG_WARN(line); break;
        case NoticeLevel::Error: LOG_ERROR(line); break;
    }
    {
        const std::lock_guard hold(lock);
        if (waiting.size() >= mostWaiting) waiting.removeFirst();
        waiting.append(notice);
        if (receiver == nullptr) return;
    }
    deliverSoon();
}

void SetNoticeSink(std::function<void(const Notice &)> next) {
    auto fresh = next ? std::make_shared<const Receiver>(std::move(next)) : nullptr;
    {
        const std::lock_guard hold(lock);
        receiver.swap(fresh);
        if (receiver == nullptr || waiting.isEmpty()) return;
    }
    deliverSoon();
}
