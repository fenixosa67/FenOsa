// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/linux/coreDump.h"

#include <sys/resource.h>

void enable_core_dumps() {
    rlimit size{RLIM_INFINITY, RLIM_INFINITY};
    if (setrlimit(RLIMIT_CORE, &size) == 0) return;
    // Only root may go above the hard limit. Up to it everybody may.
    if (getrlimit(RLIMIT_CORE, &size) != 0) return;
    size.rlim_cur = size.rlim_max;
    setrlimit(RLIMIT_CORE, &size);
}
