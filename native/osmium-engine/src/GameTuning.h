#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace osmium::game
{
    // One snapshot for all native worker threads. Zero retains upstream behavior.
    enum Profile : int { Original = 0, Competitive = 1, Balanced = 2, Quality = 3 };
    inline constexpr unsigned Smooth = 1U << 2;
    inline constexpr unsigned Roi = 1U << 3;
    inline std::atomic<unsigned> settings{Original};

    inline void Configure(int mode, bool smooth, bool roi)
    {
        unsigned value = static_cast<unsigned>(std::clamp(mode, 0, 3));
        if (smooth) value |= Smooth;
        if (roi) value |= Roi;
        settings.store(value, std::memory_order_relaxed);
    }

    inline int Mode() { return static_cast<int>(settings.load(std::memory_order_relaxed) & 3U); }
    inline bool SmoothPresentation() { return (settings.load(std::memory_order_relaxed) & Smooth) != 0; }
    inline bool CenterRoi() { return (settings.load(std::memory_order_relaxed) & Roi) != 0; }
}
