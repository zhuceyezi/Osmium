#pragma once

#include "GameTuning.h"
#include "OsmiumProtocol.h"
#include "VideoStreamLimits.h"
#include "WanVideoPolicy.h"
#include <array>
#include <mutex>
#include <numeric>

namespace osmium::game
{
    // The optional Pong tail is sent only to clients that requested this exact format.
    constexpr uint64_t kMetricsRequest = 0x31454D41474D534FULL;
    struct HostMetrics
    {
        uint32_t captureUs = 0;
        uint32_t encodeUs = 0;
        uint32_t queueUs = 0;
        uint32_t sendUs = 0;
        int32_t qpTenths = -1;
    };

    struct MetricsPong
    {
        proto::PingPongPayload pong;
        uint32_t version = 0x314D534F;
        HostMetrics metrics;
    };
    static_assert(sizeof(MetricsPong) == sizeof(proto::PingPongPayload) + 24);

    class MetricsSnapshot
    {
    public:
        void Publish(HostMetrics metrics, uint64_t nowMs)
        {
            std::lock_guard lock(m_Mutex);
            m_Value = metrics;
            m_ReceivedMs = nowMs;
        }

        bool Read(uint64_t nowMs, HostMetrics& metrics)
        {
            std::lock_guard lock(m_Mutex);
            if (!m_ReceivedMs || nowMs < m_ReceivedMs || nowMs - m_ReceivedMs > 2500) return false;
            metrics = m_Value;
            return true;
        }

    private:
        std::mutex m_Mutex;
        HostMetrics m_Value;
        uint64_t m_ReceivedMs = 0;
    };

    // Windows streams are capped at 460 fps. Size for a full two-second window.
    struct FrameIntervals
    {
        std::array<uint64_t, 1024> samples{};
        size_t count = 0;

        void Record(uint64_t intervalUs)
        {
            if (intervalUs && count < samples.size()) samples[count++] = intervalUs;
        }

        double OnePercentLow()
        {
            if (count < 100) return 0;
            const size_t slowCount = (count + 99) / 100;
            auto end = samples.begin() + count;
            auto slow = end - slowCount;
            std::nth_element(samples.begin(), slow, end);
            const auto totalUs = std::accumulate(slow, end, uint64_t{0});
            return 1'000'000.0 * slowCount / totalUs;
        }
    };

    inline video::WanVideoProfile ProfileLimits(int index, int mode)
    {
        auto limits = video::kWanVideoProfiles[index];
        if (index == video::kWanFullProfile) return limits;
        if (mode == Competitive)
        {
            // Spend scarce bits on motion in competitive mode.
            constexpr video::VideoMode motion[] = {{960, 540, 60}, {1280, 720, 90}, {1920, 1080, 120}};
            const auto& choice = motion[index];
            return {limits.maxBitrateKbps, choice.width, choice.height, choice.fps};
        }
        if (mode == Quality)
        {
            constexpr int fps[] = {30, 45, 60};
            limits.fps = fps[index];
        }
        return limits;
    }

    // Large post-startup LAN frames can fill a Wi-Fi queue in one burst.
    // Spread only these frames, including their parity, over a fraction of
    // the frame budget. Keep the existing first-frame and WAN pacers.
    inline uint64_t LanSpreadUs(uint64_t wireBytes, int fps, bool pressured)
    {
        if (wireBytes < (pressured ? 48ULL : 96ULL) * 1024) return 0;
        const uint64_t budget = (std::min)(3000, 333333 / (std::max)(1, fps));
        return (std::min)(budget, wireBytes / (pressured ? 32U : 64U));
    }

    inline video::VideoMode NextRecoveryMode(video::VideoMode current, video::VideoMode target)
    {
        for (const auto& step : {video::VideoMode{1280, 720, 60}, video::VideoMode{1920, 1080, 120},
                                 video::VideoMode{2560, 1440, 120}, video::VideoMode{3840, 2160, 120}})
        {
            auto candidate = video::FitVideoMode(target, step.width, step.height);
            if (candidate.width <= current.width && candidate.height <= current.height) continue;
            candidate.fps = (std::min)(target.fps, step.fps);
            return candidate;
        }
        if (target.fps > current.fps)
            target.fps = (std::min)(target.fps, current.fps * 2);
        return target;
    }

    // A failed probe backs off even when an encoder opens but its peer later
    // reports a decode failure. A stable step gets another chance after 20 s.
    struct RecoveryProbe
    {
        video::VideoMode target{};
        uint64_t nextMs = 0;
        uint64_t lastAttemptMs = 0;
        unsigned failures = 0;

        void Reduced(uint64_t nowMs)
        {
            if (lastAttemptMs && nowMs - lastAttemptMs < 15000)
                failures = (std::min)(failures + 1, 3U);
            else failures = 0;
            nextMs = nowMs + (20000ULL << failures);
        }
    };

    // Keep encode cost, scene complexity and network capacity independent. Only
    // accelerate a probe that already passed RTT, loss and rollback checks.
    struct SceneLoad
    {
        unsigned pressure = 0;
        uint64_t lastUpdateMs = 0;
        uint64_t busyUntilMs = 0;

        void Observe(uint64_t nowMs, int fps, int kbps, uint64_t encodeUs,
                     uint32_t bytes, float qp, int motion, proto::VideoCodecId codec)
        {
            if (lastUpdateMs && nowMs - lastUpdateMs > 250) pressure = 0;
            lastUpdateMs = nowMs;
            const uint64_t frameUs = 1'000'000ULL / (std::max)(1, fps);
            if (encodeUs > frameUs * 2) busyUntilMs = nowMs + 250;
            const uint64_t usage = static_cast<uint64_t>(bytes) * 8 * fps;
            const uint64_t target = static_cast<uint64_t>(kbps) * 1000;
            // QP thresholds are for AVC/HEVC only. Never compare AV1 quantizer scales.
            const bool highQp = codec != proto::VideoCodecId::AV1 && qp >= 31;
            const bool complex = usage > target * 12 / 10 ||
                ((highQp || motion >= 55) && usage > target * 7 / 10);
            if (complex) pressure = (std::min)(pressure + 2, 16U);
            else if (pressure) --pressure;
        }

        bool CanProbe(uint64_t nowMs) const
        {
            return pressure >= 6 && nowMs >= busyUntilMs && nowMs - lastUpdateMs < 250;
        }
    };

    // Carry fractional microseconds and discard missed deadlines rather than
    // submitting a burst of old frames to catch up after a long GPU stall.
    struct FrameClock
    {
        int remainder = 0;
        int rate = 0;

        uint64_t Advance(uint64_t deadline, uint64_t now, int fps)
        {
            if (rate != fps)
            {
                rate = fps;
                remainder = 0;
                deadline = now;
            }
            const auto interval = 1'000'000ULL / fps;
            deadline += interval;
            remainder += 1'000'000 % fps;
            if (remainder >= fps)
            {
                ++deadline;
                remainder -= fps;
            }
            if (now > deadline + interval || deadline > now + 2 * interval)
            {
                remainder = 0;
                return now;
            }
            return deadline;
        }
    };
}
