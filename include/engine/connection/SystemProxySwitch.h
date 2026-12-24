// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <atomic>
#include <memory>

namespace Engine {
    // Points the operating system's proxy setting at the program and takes it back. The systems are slow at it, so the changes
    // are made one after another on a thread of their own. From any thread.
    class SystemProxySwitch {
    public:
        enum class Setup { Off, Pending, Applied, Failed };

        // wait: returns when this change is made; events are handled meanwhile.
        void apply(bool enable, bool wait = false);
        Setup setup() const { return m_setup->load(); }

    private:
        // Shared with the changes under way, which can outlive this object.
        std::shared_ptr<std::atomic<Setup>> m_setup = std::make_shared<std::atomic<Setup>>(Setup::Off);
    };
}
