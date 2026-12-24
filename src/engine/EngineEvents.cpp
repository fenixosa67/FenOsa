// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/EngineEvents.h"

#include <QCoreApplication>

namespace Engine {
    // Never deleted: threads may still announce something while the program ends. Whichever of them is the first to ask, the object
    // belongs to the main thread, or its receivers there would be called on that other one.
    EngineEvents *EngineEvents::instance() {
        static auto *const events = [] {
            auto *created = new EngineEvents;
            if (const auto *app = QCoreApplication::instance()) created->moveToThread(app->thread());
            return created;
        }();
        return events;
    }
}
