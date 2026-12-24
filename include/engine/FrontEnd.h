// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <atomic>
#include <memory>

namespace Engine {
    class EnginePolicy;
    class TestObserver;

    // How a part of the engine reaches the window: ref->ask(...) goes to whoever is there at that moment. Until the window
    // exists, and after it has gone, that is the stand-in. All copies change together. Any thread.
    template <typename Interface>
    class FrontEndRef {
    public:
        // The stand-in has to outlive all copies.
        explicit FrontEndRef(Interface *standIn) : m_state(std::make_shared<State>(standIn, standIn)) {}

        Interface *operator->() const { return m_state->current.load(); }

        void bind(Interface *frontEnd) const { m_state->current = frontEnd != nullptr ? frontEnd : m_state->standIn; }

    private:
        struct State {
            Interface *standIn;
            std::atomic<Interface *> current;
            State(Interface *first, Interface *now) : standIn(first), current(now) {}
        };
        std::shared_ptr<State> m_state;
    };

    using PolicyRef = FrontEndRef<EnginePolicy>;
    using ObserverRef = FrontEndRef<TestObserver>;
} // namespace Engine
