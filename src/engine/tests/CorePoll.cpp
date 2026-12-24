// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/CorePoll.h"

#include "include/base/Threads.h"

#include <QThread>

#include <utility>

namespace Engine::Measuring {
    CorePoll::CorePoll(int intervalMs, std::function<void()> look) {
        runOnNewThread([over = over, intervalMs, look = std::move(look)] {
            for (;;) {
                QThread::msleep(intervalMs);
                if (*over) return;
                look();
            }
        });
    }
}
