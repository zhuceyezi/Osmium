#pragma once

#include "OsmiumCommon.h"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <opus.h>

extern "C" {
#include <libswresample/swresample.h>
}

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace osmium
{
    class ClientMicCapture
    {
    public:
        ClientMicCapture() = default;
        ~ClientMicCapture();

        using EncodedMicCallback = std::function<void(const uint8_t* opusData, int bytes, int sampleCount)>;

        static std::vector<OsmiumAudioDeviceInfo> EnumerateMicDevices(HRESULT& error);

        bool Start(const std::string& deviceIdUtf8, EncodedMicCallback callback);
        void Stop();
        void SetMuted(bool muted) { m_Muted.store(muted); }
        bool IsStopped() const { return m_StopFlag.load(); }
        bool IsRunning() const { return m_Running.load(); }
        HRESULT LastError() const { return m_LastError.load(); }
        int32_t PeakPercent() const { return m_PeakPercent.load(); }

    private:
        void CaptureThreadProc(std::string deviceIdUtf8);

        EncodedMicCallback m_Callback;
        std::thread m_Thread;
        std::atomic<bool> m_StopFlag{false};
        std::atomic<bool> m_Running{false};
        std::atomic<bool> m_Muted{false};
        std::atomic<HRESULT> m_LastError{S_OK};
        std::atomic<int32_t> m_PeakPercent{0};
    };
}
