// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace Fenosa {
    // A receiver that is set, replaced and read on any thread. A call in progress keeps its receiver alive.
    template<typename... Args>
    class Sink {
    public:
        using Receiver = std::function<void(Args...)>;

        void set(Receiver receiver) {
            auto fresh = receiver ? std::make_shared<const Receiver>(std::move(receiver)) : nullptr;
            const std::lock_guard lock(mutex);
            current.swap(fresh);
            // `fresh` now holds the old receiver, and as the first local it is destroyed after the lock.
        }

        [[nodiscard]] std::shared_ptr<const Receiver> get() const {
            const std::lock_guard lock(mutex);
            return current;
        }

        // False when there is no receiver. Never called under the lock.
        bool send(const Args &...args) const {
            const auto receiver = get();
            if (receiver) (*receiver)(args...);
            return receiver != nullptr;
        }

    private:
        mutable std::mutex mutex;
        std::shared_ptr<const Receiver> current;
    };
}
