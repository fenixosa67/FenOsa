// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <map>
#include <memory>

namespace Configs {
    // The records that are in use somewhere, by number. Whoever asks for one of them again gets the same object, so a change made
    // in one place is seen in all. Holds none of them alive, and does not lock: the owner does.
    template<typename Object>
    class LiveObjects {
    public:
        std::shared_ptr<Object> find(int id) {
            const auto place = objects.find(id);
            if (place == objects.end()) return nullptr;
            auto object = place->second.lock();
            if (object == nullptr) objects.erase(place);
            return object;
        }

        void add(int id, const std::shared_ptr<Object> &object) { objects[id] = object; }

        void remove(int id) { objects.erase(id); }

    private:
        std::map<int, std::weak_ptr<Object>> objects;
    };
}
