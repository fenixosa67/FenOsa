// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Fenosa::Motion {
    // Whether anything on the screen may move: the user's switch, and the wish that the system has been told. Cheap.
    bool allowed();
    // The system's own setting. On Linux it is read once and then remembered.
    bool systemWantsLess();
} // namespace Fenosa::Motion
