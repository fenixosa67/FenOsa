// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/ParseDiagnostics.h"

namespace Configs::ParseDiag {
    namespace {
        thread_local Scope *listener = nullptr;
    }

    Scope::Scope() : outer(std::exchange(listener, this)) {}

    Scope::~Scope() { listener = outer; }

    bool Active() { return listener != nullptr; }

    void Report(Issue issue) {
        if (listener != nullptr) listener->heard << std::move(issue);
    }
}
