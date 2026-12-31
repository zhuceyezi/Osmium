#include "ClientMicCapture.h"

#include <functiondiscoverykeys_devpkey.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <system_error>

namespace osmium
{
    using Microsoft::WRL::ComPtr;

    namespace
    {
        ComPtr<IMMDeviceEnumerator> CreateMicDeviceEnumerator(HRESULT& hr)
        {
            ComPtr<IMMDeviceEnumerator> enumerator;
            hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
            if (FAILED(hr))
            {
                OSM_LOG_WARN("Client microphone enumerator creation failed (hr=0x%08X)", static_cast<uint32_t>(hr));
                return {};
            }
            return enumerator;
        }

        std::string WideToUtf8(const wchar_t* wide)
        {
            if (!wide || !*wide) return {};
            int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
            if (n <= 1) return {};
            std::string s(static_cast<size_t>(n), '\0');
            if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, s.data(), n, nullptr, nullptr)) return {};
            s.pop_back();
            return s;
        }

        std::wstring Utf8ToWideLocal(const std::string& utf8)
        {
            if (utf8.empty()) return {};
            int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            if (n <= 0) return {};
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
            return w;
        }
    }

    ClientMicCapture::~ClientMicCapture()
    {
        Stop();
    }

    std::vector<OsmiumAudioDeviceInfo> ClientMicCapture::EnumerateMicDevices(HRESULT& error)
    {
        std::vector<OsmiumAudioDeviceInfo> result;
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hrCom) && hrCom != RPC_E_CHANGED_MODE)
        {
            error = hrCom;
            return result;
        }

        {
            auto en = CreateMicDeviceEnumerator(error);
            if (en)
            {
                std::wstring defaultId;
                ComPtr<IMMDevice> defDev;
                if (SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &defDev)) ||
                    SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eCommunications, &defDev)))
                {
                    LPWSTR wid = nullptr;
                    if (SUCCEEDED(defDev->GetId(&wid)) && wid)
                    {
                        defaultId = wid;
                        CoTaskMemFree(wid);
                    }
                }

                ComPtr<IMMDeviceCollection> col;
                UINT count = 0;
                HRESULT hr = en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col);
                if (SUCCEEDED(hr)) hr = col->GetCount(&count);
                if (FAILED(hr))
                {
                    error = hr;
                    OSM_LOG_WARN("Client microphone enumeration failed (hr=0x%08X)", static_cast<uint32_t>(hr));
                }
                else
                {
                    for (UINT i = 0; i < count; ++i)
                    {
                        ComPtr<IMMDevice> dev;
                        if (FAILED(hr = col->Item(i, &dev))) { error = hr; continue; }

                        LPWSTR wid = nullptr;
                        if (FAILED(hr = dev->GetId(&wid)) || !wid) { error = FAILED(hr) ? hr : E_FAIL; continue; }
                        std::wstring idW(wid);
                        CoTaskMemFree(wid);

                        std::wstring friendlyW;
                        ComPtr<IPropertyStore> ps;
                        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)))
                        {
                            PROPVARIANT pv{};
                            PropVariantInit(&pv);
                            if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.
                                pwszVal)
                            {
                                friendlyW = pv.pwszVal;
                            }
                            PropVariantClear(&pv);
                        }

                        if (friendlyW.find(L"Osmium Virtual") != std::wstring::npos)
                        {
                            continue;
                        }

                        OsmiumAudioDeviceInfo info{};
                        const auto id = WideToUtf8(idW.c_str());
                        if (id.empty() || id.size() >= sizeof(info.id))
                        {
                            error = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                            continue;
                        }
                        info.index = static_cast<int32_t>(result.size());
                        info.isDefault = (!defaultId.empty() && idW == defaultId) ? 1 : 0;
                        CopyStringSafe(info.id, sizeof(info.id), id);
                        CopyStringSafe(info.name, sizeof(info.name), WideToUtf8(friendlyW.c_str()));
                        result.push_back(info);
                    }
                }
            }
        }

        if (SUCCEEDED(hrCom)) CoUninitialize();
        return result;
    }

    bool ClientMicCapture::Start(const std::string& deviceIdUtf8, EncodedMicCallback callback)
    {
        Stop();
        m_LastError.store(S_OK);
        m_Callback = std::move(callback);
        m_StopFlag.store(false);
        try
        {
            m_Thread = std::thread(&ClientMicCapture::CaptureThreadProc, this, deviceIdUtf8);
        }
        catch (const std::system_error&)
        {
            m_LastError.store(E_FAIL);
            m_StopFlag.store(true);
            return false;
        }
        return true;
    }

    void ClientMicCapture::Stop()
    {
        m_StopFlag.store(true);
        if (m_Thread.joinable())
        {
            m_Thread.join();
        }
        m_Running.store(false);
        m_PeakPercent.store(0);
    }

    void ClientMicCapture::CaptureThreadProc(std::string deviceIdUtf8)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        HRESULT hrAudio = hrCom;
        auto en = SUCCEEDED(hrCom) || hrCom == RPC_E_CHANGED_MODE
            ? CreateMicDeviceEnumerator(hrAudio) : ComPtr<IMMDeviceEnumerator>{};
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        WAVEFORMATEX* mixFmt = nullptr;
        OpusEncoder* opus = nullptr;
        SwrContext* swr = nullptr;
        HANDLE audioEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        bool useEventDriven = false;

        auto cleanup = [&](HRESULT error = S_OK)
        {
            if (FAILED(error) && !m_StopFlag.load())
            {
                m_LastError.store(error);
                OSM_LOG_WARN("Client microphone capture failed (hr=0x%08X)", static_cast<uint32_t>(error));
            }
            m_StopFlag.store(true);
            m_Running.store(false);
            m_PeakPercent.store(0);
            if (mixFmt)
            {
                CoTaskMemFree(mixFmt);
                mixFmt = nullptr;
            }
            capture.Reset();
            if (client)
            {
                client->Stop();
                client.Reset();
            }
            if (audioEvent)
            {
                CloseHandle(audioEvent);
                audioEvent = nullptr;
            }
            device.Reset();
            en.Reset();
            if (swr)
            {
                swr_free(&swr);
                swr = nullptr;
            }
            if (opus)
            {
                opus_encoder_destroy(opus);
                opus = nullptr;
            }
            if (SUCCEEDED(hrCom)) CoUninitialize();
        };

        if (!en)
        {
            cleanup(FAILED(hrAudio) ? hrAudio : E_FAIL);
            return;
        }

        HRESULT hrDev = deviceIdUtf8.empty()
            ? en->GetDefaultAudioEndpoint(eCapture, eConsole, &device)
            : en->GetDevice(Utf8ToWideLocal(deviceIdUtf8).c_str(), &device);
        if (FAILED(hrDev) && deviceIdUtf8.empty())
            hrDev = en->GetDefaultAudioEndpoint(eCapture, eCommunications, &device);
        if (FAILED(hrDev) || !device)
        {
            cleanup(FAILED(hrDev) ? hrDev : HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
            return;
        }

        auto activate = [&]() -> HRESULT
        {
            client.Reset();
            return device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(client.GetAddressOf()));
        };
        hrAudio = activate();
        if (SUCCEEDED(hrAudio) && client) hrAudio = client->GetMixFormat(&mixFmt);
        if (FAILED(hrAudio) || !mixFmt)
        {
            cleanup(FAILED(hrAudio) ? hrAudio : E_FAIL);
            return;
        }

        AVSampleFormat inFmt = AV_SAMPLE_FMT_NONE;
        const auto* ext = mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
            mixFmt->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)
            ? reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt) : nullptr;
        if (mixFmt->wFormatTag == WAVE_FORMAT_PCM || (ext && ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM))
        {
            if (mixFmt->wBitsPerSample == 16) inFmt = AV_SAMPLE_FMT_S16;
            else if (mixFmt->wBitsPerSample == 32) inFmt = AV_SAMPLE_FMT_S32;
            else if (mixFmt->wBitsPerSample == 8) inFmt = AV_SAMPLE_FMT_U8;
        }
        else if (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                 (ext && ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
        {
            if (mixFmt->wBitsPerSample == 32) inFmt = AV_SAMPLE_FMT_FLT;
            else if (mixFmt->wBitsPerSample == 64) inFmt = AV_SAMPLE_FMT_DBL;
        }

        DWORD streamFlags = 0;
        if (inFmt == AV_SAMPLE_FMT_NONE || !mixFmt->nSamplesPerSec || !mixFmt->nChannels ||
            mixFmt->nBlockAlign != mixFmt->nChannels * av_get_bytes_per_sample(inFmt))
        {
            *mixFmt = WAVEFORMATEX{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0};
            inFmt = AV_SAMPLE_FMT_FLT;
            streamFlags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        }
        if (audioEvent)
        {
            hrAudio = client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                         200000, 0, mixFmt, nullptr);
            if (SUCCEEDED(hrAudio)) hrAudio = client->SetEventHandle(audioEvent);
            useEventDriven = SUCCEEDED(hrAudio);
            if (!useEventDriven && hrAudio != E_ACCESSDENIED && hrAudio != AUDCLNT_E_DEVICE_IN_USE &&
                hrAudio != AUDCLNT_E_DEVICE_INVALIDATED && hrAudio != AUDCLNT_E_SERVICE_NOT_RUNNING)
                hrAudio = activate();
        }
        if (SUCCEEDED(hrAudio) && !useEventDriven)
            hrAudio = client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, 200000, 0, mixFmt, nullptr);
        if (SUCCEEDED(hrAudio)) hrAudio = client->GetService(IID_PPV_ARGS(&capture));
        if (FAILED(hrAudio) || !capture)
        {
            cleanup(FAILED(hrAudio) ? hrAudio : E_FAIL);
            return;
        }

        if (m_Callback)
        {
            int opusErr = OPUS_OK;
            opus = opus_encoder_create(48000, 2, OPUS_APPLICATION_VOIP, &opusErr);
            if (!opus || opusErr != OPUS_OK)
            {
                cleanup(E_FAIL);
                return;
            }
            opus_encoder_ctl(opus, OPUS_SET_BITRATE(64000));
            opus_encoder_ctl(opus, OPUS_SET_COMPLEXITY(5));
            opus_encoder_ctl(opus, OPUS_SET_INBAND_FEC(1));
            opus_encoder_ctl(opus, OPUS_SET_PACKET_LOSS_PERC(5));
        }

        AVChannelLayout outLayout{}, inLayout{};
        av_channel_layout_default(&outLayout, 2);
        av_channel_layout_default(&inLayout, mixFmt->nChannels);

        if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, 48000,
                                &inLayout, inFmt, static_cast<int>(mixFmt->nSamplesPerSec), 0, nullptr) < 0 ||
            swr_init(swr) < 0)
        {
            cleanup(AUDCLNT_E_UNSUPPORTED_FORMAT);
            return;
        }

        if (m_StopFlag.load() || FAILED(hrAudio = client->Start()))
        {
            cleanup(hrAudio);
            return;
        }

        m_Running.store(true);
        OSM_LOG_INFO("Client WASAPI microphone capture started (%u Hz, %u ch -> 48kHz Opus)",
                     mixFmt->nSamplesPerSec, mixFmt->nChannels);

        constexpr int kFrameSamples = 960;
        constexpr size_t kFrameFloats = static_cast<size_t>(kFrameSamples) * 2;
        std::vector<float> fifo;
        fifo.reserve(kFrameFloats * 8);
        size_t fifoReadPos = 0;
        std::vector<float> resampled(4096 * 2);
        uint8_t opusBuf[1500]{};

        while (!m_StopFlag.load())
        {
            UINT32 pktLen = 0;
            if (FAILED(hrAudio = capture->GetNextPacketSize(&pktLen))) break;
            if (pktLen == 0)
            {
                if (useEventDriven && audioEvent)
                {
                    WaitForSingleObject(audioEvent, 15);
                }
                else
                {
                    Sleep(4);
                }
                continue;
            }

            while (pktLen > 0 && !m_StopFlag.load())
            {
                BYTE* pData = nullptr;
                UINT32 numFrames = 0;
                DWORD flags = 0;
                hrAudio = capture->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr);
                if (FAILED(hrAudio) || hrAudio == AUDCLNT_S_BUFFER_EMPTY) break;

                if (numFrames > 0)
                {
                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || m_Muted.load())
                    {
                        size_t outCount = static_cast<size_t>((uint64_t(numFrames) * 48000ULL) / mixFmt->
                            nSamplesPerSec);
                        fifo.insert(fifo.end(), outCount * 2, 0.0f);
                    }
                    else
                    {
                        const uint8_t* inPtr[1] = {pData};
                        const int samples = swr_get_out_samples(swr, static_cast<int>(numFrames));
                        if (samples < 0 || samples > 48000 * 4)
                        {
                            capture->ReleaseBuffer(numFrames);
                            hrAudio = AUDCLNT_E_UNSUPPORTED_FORMAT;
                            break;
                        }
                        const int maxOut = samples + 64;
                        if (static_cast<int>(resampled.size()) < maxOut * 2)
                        {
                            resampled.resize(static_cast<size_t>(maxOut) * 2);
                        }
                        uint8_t* outPtr[1] = {reinterpret_cast<uint8_t*>(resampled.data())};
                        int converted = swr_convert(swr, outPtr, maxOut, inPtr, static_cast<int>(numFrames));
                        if (converted < 0)
                        {
                            capture->ReleaseBuffer(numFrames);
                            hrAudio = AUDCLNT_E_UNSUPPORTED_FORMAT;
                            break;
                        }
                        if (converted > 0)
                        {
                            fifo.insert(fifo.end(), resampled.data(),
                                        resampled.data() + static_cast<size_t>(converted) * 2);
                        }
                    }
                }

                if (FAILED(hrAudio = capture->ReleaseBuffer(numFrames))) break;

                while (!m_StopFlag.load() && fifo.size() - fifoReadPos >= kFrameFloats)
                {
                    float peak = 0;
                    for (size_t i = 0; i < kFrameFloats; ++i)
                        peak = std::max(peak, std::abs(fifo[fifoReadPos + i]));
                    m_PeakPercent.store(static_cast<int32_t>(std::min(1.0f, peak) * 100));
                    if (!opus)
                    {
                        fifoReadPos += kFrameFloats;
                        continue;
                    }
                    int encoded = opus_encode_float(opus, fifo.data() + fifoReadPos, kFrameSamples, opusBuf,
                                                    sizeof(opusBuf));
                    if (encoded < 0)
                    {
                        cleanup(E_FAIL);
                        return;
                    }
                    if (encoded > 0 && m_Callback && !m_StopFlag.load())
                    {
                        m_Callback(opusBuf, encoded, kFrameSamples);
                    }
                    fifoReadPos += kFrameFloats;
                }
                if (fifoReadPos == fifo.size())
                {
                    fifo.clear();
                    fifoReadPos = 0;
                }
                else if (fifoReadPos >= kFrameFloats * 4)
                {
                    fifo.erase(fifo.begin(), fifo.begin() + static_cast<ptrdiff_t>(fifoReadPos));
                    fifoReadPos = 0;
                }

                if (FAILED(hrAudio = capture->GetNextPacketSize(&pktLen))) break;
            }
            if (FAILED(hrAudio)) break;
        }

        cleanup(hrAudio);
    }
}
