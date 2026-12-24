// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/tests/TestTypes.h"

namespace Engine::Measuring {
    // Those in groups whose unavailable profiles are to go after a URL test.
    QList<int> InAutoClearedGroups(const TestedProfiles &tested);

    // Removes the unavailable ones of `clearable`, and says for how many the test had no meaning.
    void CleanUpAfterUrlTest(const QList<int> &clearable, int offline);
}
