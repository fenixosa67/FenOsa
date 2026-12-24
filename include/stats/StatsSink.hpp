// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/stats/connections/connectionLister.hpp"

namespace Stats {
    // About once a second, in bytes per second. All rates are 0 while no profile runs, and until they are known.
    struct TrafficSample {
        bool coreRunning = false;
        double proxyDown = 0;
        double proxyUp = 0;
        double directDown = 0;
        double directUp = 0;
    };

    // Whoever shows the traffic. Main thread only, like the two functions below.
    class StatsSink {
    public:
        virtual ~StatsSink() = default;
        virtual void onTrafficSample(const TrafficSample &sample) = 0;
    };

    inline StatsSink *statsSink = nullptr;

    inline void SetStatsSink(StatsSink *sink) { statsSink = sink; }
    inline StatsSink *CurrentStatsSink() { return statsSink; }
}
