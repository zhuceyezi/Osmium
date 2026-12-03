#include "VideoCapture.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <utility>

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <unistd.h>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace osmium::linuxhost
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr uint32_t kMaxSourceDimension = 8192;
        constexpr uint64_t kMaxSourcePixels = 8192ULL * 4320;

        struct PipeWireFd
        {
            int value;

            ~PipeWireFd()
            {
                if (value >= 0)
                    close(value);
            }
        };

        struct PackedFormat
        {
            AVPixelFormat pixelFormat;
            int bytesPerPixel;
        };

        constexpr PackedFormat packedFormat(uint32_t format)
        {
            switch (format)
            {
                case SPA_VIDEO_FORMAT_BGRx: return {AV_PIX_FMT_BGR0, 4};
                case SPA_VIDEO_FORMAT_BGRA: return {AV_PIX_FMT_BGRA, 4};
                case SPA_VIDEO_FORMAT_RGBx: return {AV_PIX_FMT_RGB0, 4};
                case SPA_VIDEO_FORMAT_RGBA: return {AV_PIX_FMT_RGBA, 4};
                case SPA_VIDEO_FORMAT_xBGR: return {AV_PIX_FMT_0BGR, 4};
                case SPA_VIDEO_FORMAT_ABGR: return {AV_PIX_FMT_ABGR, 4};
                case SPA_VIDEO_FORMAT_xRGB: return {AV_PIX_FMT_0RGB, 4};
                case SPA_VIDEO_FORMAT_ARGB: return {AV_PIX_FMT_ARGB, 4};
                case SPA_VIDEO_FORMAT_BGR: return {AV_PIX_FMT_BGR24, 3};
                case SPA_VIDEO_FORMAT_RGB: return {AV_PIX_FMT_RGB24, 3};
                default: return {AV_PIX_FMT_NONE, 0};
            }
        }

        struct RawFrame
        {
            std::vector<uint8_t> pixels;
            int width = 0;
            int height = 0;
            int stride = 0;
            AVPixelFormat format = AV_PIX_FMT_NONE;
            Clock::time_point capturedAt;
        };

        struct ImageView
        {
            const uint8_t* firstRow;
            ptrdiff_t stride;
        };

        std::optional<ImageView> viewOf(const spa_buffer* buffer, size_t rowBytes, int height)
        {
            if (!buffer || buffer->n_datas != 1 || !buffer->datas)
                return std::nullopt;
            const spa_data& data = buffer->datas[0];
            if ((data.type != SPA_DATA_MemFd && data.type != SPA_DATA_MemPtr) ||
                !data.data || !data.chunk || !data.maxsize)
                return std::nullopt;

            const spa_chunk& chunk = *data.chunk;
            if (chunk.flags & (SPA_CHUNK_FLAG_CORRUPTED | SPA_CHUNK_FLAG_EMPTY))
                return std::nullopt;
            const auto* header = static_cast<const spa_meta_header*>(
                spa_buffer_find_meta_data(buffer, SPA_META_Header, sizeof(spa_meta_header)));
            if (header && (header->flags & SPA_META_HEADER_FLAG_CORRUPTED))
                return std::nullopt;

            const int64_t stride = chunk.stride;
            const uint64_t absoluteStride = stride < 0 ? -stride : stride;
            const uint32_t offset = chunk.offset % data.maxsize;
            const uint32_t available = std::min(chunk.size, data.maxsize - offset);
            const uint64_t rowOffset = absoluteStride * (height - 1);
            if (absoluteStride < rowBytes || rowOffset + rowBytes > available)
                return std::nullopt;

            const auto* firstRow = static_cast<const uint8_t*>(data.data) + offset;
            if (stride < 0)
                firstRow += rowOffset;
            return ImageView{firstRow, static_cast<ptrdiff_t>(stride)};
        }
    }

    struct VideoCapture::Impl
    {
        ~Impl()
        {
            disconnect();
            av_packet_free(&packet);
            av_frame_free(&encodedFrame);
            avcodec_free_context(&encoder);
            sws_freeContext(scaler);
        }

        void fail(const char* message, const char* detail = nullptr)
        {
            if (!hasFailed.exchange(true))
                std::fprintf(stderr, "Video capture: %s%s%s\n", message,
                             detail ? ": " : "", detail ? detail : "");
        }

        void disconnect()
        {
            if (loopStarted)
            {
                pw_thread_loop_stop(loop);
                loopStarted = false;
            }
            if (stream)
            {
                spa_hook_remove(&streamListener);
                pw_stream_destroy(std::exchange(stream, nullptr));
            }
            if (core)
            {
                spa_hook_remove(&coreListener);
                pw_core_disconnect(std::exchange(core, nullptr));
            }
            if (context)
                pw_context_destroy(std::exchange(context, nullptr));
            if (loop)
                pw_thread_loop_destroy(std::exchange(loop, nullptr));
        }

        bool connect(PipeWireFd& fd, uint32_t nodeId)
        {
            static const bool initialized = [] {
                pw_init(nullptr, nullptr);
                return true;
            }();
            (void)initialized;

            loop = pw_thread_loop_new("osmium-capture", nullptr);
            if (!loop)
                return false;
            context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
            if (!context)
                return false;
            core = pw_context_connect_fd(context, std::exchange(fd.value, -1), nullptr, 0);
            if (!core)
                return false;

            static const pw_core_events coreEvents = [] {
                pw_core_events events{};
                events.version = PW_VERSION_CORE_EVENTS;
                events.error = [](void* data, uint32_t id, int, int, const char* message) {
                    if (id == PW_ID_CORE)
                        static_cast<Impl*>(data)->fail("PipeWire connection failed", message);
                };
                return events;
            }();
            pw_core_add_listener(core, &coreListener, &coreEvents, this);

            stream = pw_stream_new(core, "Osmium screen capture",
                                   pw_properties_new(PW_KEY_MEDIA_TYPE, "Video",
                                                     PW_KEY_MEDIA_CATEGORY, "Capture",
                                                     PW_KEY_MEDIA_ROLE, "Screen", nullptr));
            if (!stream)
                return false;

            static const pw_stream_events streamEvents = [] {
                pw_stream_events events{};
                events.version = PW_VERSION_STREAM_EVENTS;
                events.state_changed = [](void* data, pw_stream_state before,
                                          pw_stream_state state, const char* error) {
                    if (state == PW_STREAM_STATE_ERROR ||
                        (state == PW_STREAM_STATE_UNCONNECTED &&
                         (before == PW_STREAM_STATE_PAUSED || before == PW_STREAM_STATE_STREAMING)))
                        static_cast<Impl*>(data)->fail("PipeWire stream stopped", error);
                };
                events.param_changed = [](void* data, uint32_t id, const spa_pod* param) {
                    if (id == SPA_PARAM_Format)
                        static_cast<Impl*>(data)->configureFormat(param);
                };
                events.process = [](void* data) { static_cast<Impl*>(data)->process(); };
                return events;
            }();
            pw_stream_add_listener(stream, &streamListener, &streamEvents, this);

            alignas(8) uint8_t storage[1024];
            auto builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
            const spa_rectangle defaultSize{1920, 1080};
            const spa_rectangle minSize{2, 2};
            const spa_rectangle maxSize{kMaxSourceDimension, kMaxSourceDimension};
            const spa_fraction variableRate{0, 1};
            const spa_fraction maxSourceRate{1000, 1};
            const spa_pod* params[] = {
                static_cast<const spa_pod*>(spa_pod_builder_add_object(
                    &builder, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
                    SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
                    SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
                    SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(11,
                        SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRA,
                        SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_RGBA, SPA_VIDEO_FORMAT_xBGR,
                        SPA_VIDEO_FORMAT_ABGR, SPA_VIDEO_FORMAT_xRGB, SPA_VIDEO_FORMAT_ARGB,
                        SPA_VIDEO_FORMAT_BGR, SPA_VIDEO_FORMAT_RGB),
                    SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&defaultSize, &minSize, &maxSize),
                    SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(
                        &variableRate, &variableRate, &maxSourceRate)))
            };

            const auto flags = static_cast<pw_stream_flags>(
                PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_DONT_RECONNECT);
            if (pw_stream_connect(stream, PW_DIRECTION_INPUT, nodeId, flags, params, 1) < 0)
                return false;
            loopStarted = pw_thread_loop_start(loop) >= 0;
            return loopStarted;
        }

        void configureFormat(const spa_pod* param)
        {
            if (!param)
            {
                sourceFormat = {};
                return;
            }

            uint32_t type = 0;
            uint32_t subtype = 0;
            spa_video_info_raw info{};
            if (spa_format_parse(param, &type, &subtype) < 0 || type != SPA_MEDIA_TYPE_video ||
                subtype != SPA_MEDIA_SUBTYPE_raw || spa_format_video_raw_parse(param, &info) < 0 ||
                packedFormat(info.format).pixelFormat == AV_PIX_FMT_NONE ||
                info.size.width < 2 || info.size.height < 2 ||
                info.size.width > kMaxSourceDimension || info.size.height > kMaxSourceDimension ||
                uint64_t{info.size.width} * info.size.height > kMaxSourcePixels)
            {
                sourceFormat = {};
                fail("unsupported PipeWire video format or size");
                return;
            }
            sourceFormat = info;

            alignas(8) uint8_t storage[512];
            auto builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
            const spa_pod* params[] = {
                static_cast<const spa_pod*>(spa_pod_builder_add_object(
                    &builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                    SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
                    SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
                    SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(
                        (1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr)))),
                static_cast<const spa_pod*>(spa_pod_builder_add_object(
                    &builder, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
                    SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
                    SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))))
            };
            if (pw_stream_update_params(stream, params, 2) < 0)
                fail("could not negotiate mapped PipeWire buffers");
        }

        void process()
        {
            const auto format = packedFormat(sourceFormat.format);
            const int width = sourceFormat.size.width;
            const int height = sourceFormat.size.height;
            const int rowBytes = width * format.bytesPerPixel;
            pw_buffer* latest = nullptr;
            ImageView image{};
            while (auto* buffer = pw_stream_dequeue_buffer(stream))
            {
                auto view = rowBytes ? viewOf(buffer->buffer, rowBytes, height) : std::nullopt;
                if (!view)
                {
                    pw_stream_queue_buffer(stream, buffer);
                    continue;
                }
                if (latest)
                    pw_stream_queue_buffer(stream, latest);
                latest = buffer;
                image = *view;
            }
            if (!latest)
                return;

            captureFrame.capturedAt = Clock::now();
            captureFrame.width = width;
            captureFrame.height = height;
            captureFrame.stride = rowBytes;
            captureFrame.format = format.pixelFormat;
            const size_t imageSize = static_cast<size_t>(rowBytes) * height;
            try
            {
                // libswscale permits SIMD reads past the end of the input plane.
                captureFrame.pixels.resize(imageSize + AV_INPUT_BUFFER_PADDING_SIZE);
            }
            catch (const std::bad_alloc&)
            {
                pw_stream_queue_buffer(stream, latest);
                fail("could not allocate a screen frame");
                return;
            }

            auto* destination = captureFrame.pixels.data();
            if (image.stride == rowBytes)
                std::memcpy(destination, image.firstRow, imageSize);
            else
            {
                for (int row = 0; row < height; ++row)
                    std::memcpy(destination + static_cast<ptrdiff_t>(row) * rowBytes,
                                image.firstRow + static_cast<ptrdiff_t>(row) * image.stride, rowBytes);
            }
            pw_stream_queue_buffer(stream, latest);

            // Copy outside the mutex and swap storage so slow encoding never queues up frames.
            const std::lock_guard lock(frameMutex);
            std::swap(captureFrame, pendingFrame);
            pending = true;
        }

        bool openEncoder(int width, int height)
        {
            av_frame_free(&encodedFrame);
            avcodec_free_context(&encoder);
            encoder = avcodec_alloc_context3(codec);
            encodedFrame = av_frame_alloc();
            if (!encoder || !encodedFrame)
                return false;

            encoder->width = width;
            encoder->height = height;
            encoder->pix_fmt = AV_PIX_FMT_YUV420P;
            encoder->time_base = {1, fps};
            encoder->framerate = {fps, 1};
            encoder->sample_aspect_ratio = {1, 1};
            encoder->bit_rate = int64_t{bitrateKbps} * 1000;
            encoder->rc_max_rate = encoder->bit_rate;
            encoder->rc_buffer_size = static_cast<int>(encoder->bit_rate / 4);
            encoder->gop_size = fps * 2;
            encoder->max_b_frames = 0;
            encoder->color_range = AVCOL_RANGE_MPEG;
            encoder->colorspace = AVCOL_SPC_BT709;

            if (av_opt_set(encoder->priv_data, "preset", "ultrafast", 0) < 0 ||
                av_opt_set(encoder->priv_data, "tune", "zerolatency", 0) < 0 ||
                av_opt_set(encoder->priv_data, "profile", "baseline", 0) < 0 ||
                av_opt_set(encoder->priv_data, "forced-idr", "1", 0) < 0 ||
                av_opt_set(encoder->priv_data, "x264-params", "annexb=1:repeat-headers=1:scenecut=0", 0) < 0 ||
                avcodec_open2(encoder, codec, nullptr) < 0)
                return false;

            encodedFrame->width = width;
            encodedFrame->height = height;
            encodedFrame->format = encoder->pix_fmt;
            encodedFrame->color_range = encoder->color_range;
            encodedFrame->colorspace = encoder->colorspace;
            return av_frame_get_buffer(encodedFrame, 32) >= 0;
        }

        std::optional<VideoFrame> nextFrame(bool forceKeyFrame)
        {
            keyFrameRequested |= forceKeyFrame;
            const auto now = Clock::now();
            if (hasFailed || now < nextEncodeAt)
                return std::nullopt;

            bool newFrame = false;
            {
                // A busy capture callback can leave the frame for the next media worker tick.
                const std::unique_lock lock(frameMutex, std::try_to_lock);
                if (!lock)
                    return std::nullopt;
                if (pending)
                {
                    std::swap(pendingFrame, encodingFrame);
                    pending = false;
                    newFrame = true;
                }
            }
            const auto& image = encodingFrame;
            if (image.pixels.empty() || (!newFrame && !keyFrameRequested))
                return std::nullopt;

            const bool portrait = image.height > image.width;
            int maxWidth = portrait ? 1080 : 1920;
            int maxHeight = portrait ? 1920 : 1080;
            if (requestedWidth > 0)
                maxWidth = std::min(maxWidth, requestedWidth);
            if (requestedHeight > 0)
                maxHeight = std::min(maxHeight, requestedHeight);
            const double scale = std::min({1.0, double(maxWidth) / image.width, double(maxHeight) / image.height});
            const int width = std::max(2, static_cast<int>(image.width * scale) & ~1);
            const int height = std::max(2, static_cast<int>(image.height * scale) & ~1);
            if (!encoder || encoder->width != width || encoder->height != height)
            {
                if (!openEncoder(width, height))
                {
                    fail("could not start the libx264 encoder");
                    return std::nullopt;
                }
                keyFrameRequested = true;
            }

            if (!scaler || scaleWidth != image.width || scaleHeight != image.height ||
                scaleFormat != image.format || scaledWidth != width || scaledHeight != height)
            {
                scaler = sws_getCachedContext(scaler, image.width, image.height, image.format,
                                              width, height, AV_PIX_FMT_YUV420P, SWS_BILINEAR,
                                              nullptr, nullptr, nullptr);
                const int* matrix = sws_getCoefficients(SWS_CS_ITU709);
                if (!scaler || sws_setColorspaceDetails(scaler, matrix, 1, matrix, 0, 0, 1 << 16, 1 << 16) < 0)
                {
                    fail("could not set up screen color conversion");
                    return std::nullopt;
                }
                scaleWidth = image.width;
                scaleHeight = image.height;
                scaleFormat = image.format;
                scaledWidth = width;
                scaledHeight = height;
            }
            const uint8_t* source[4] = {image.pixels.data()};
            const int sourceStride[4] = {image.stride};
            if (av_frame_make_writable(encodedFrame) < 0 ||
                sws_scale(scaler, source, sourceStride, 0, image.height,
                          encodedFrame->data, encodedFrame->linesize) != height)
            {
                fail("could not convert the captured screen frame");
                return std::nullopt;
            }

            encodedFrame->pts = nextFramePts++;
            encodedFrame->pict_type = keyFrameRequested ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
            keyFrameRequested = false;
            const auto interval = std::chrono::nanoseconds(1000000000LL / fps);
            nextEncodeAt += interval;
            if (nextEncodeAt <= now)
                nextEncodeAt = now + interval;
            if (avcodec_send_frame(encoder, encodedFrame) < 0 ||
                avcodec_receive_packet(encoder, packet) < 0)
            {
                fail("libx264 did not produce a low-latency video frame");
                return std::nullopt;
            }

            lastFrameTimestamp = std::max(lastFrameTimestamp, newFrame ? image.capturedAt : now);
            VideoFrame frame{
                std::vector<uint8_t>(packet->data, packet->data + packet->size),
                static_cast<uint16_t>(width),
                static_cast<uint16_t>(height),
                (packet->flags & AV_PKT_FLAG_KEY) != 0,
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                    lastFrameTimestamp.time_since_epoch()).count()),
                static_cast<uint32_t>(image.width),
                static_cast<uint32_t>(image.height)
            };
            av_packet_unref(packet);
            return frame;
        }

        pw_thread_loop* loop = nullptr;
        pw_context* context = nullptr;
        pw_core* core = nullptr;
        pw_stream* stream = nullptr;
        spa_hook coreListener{};
        spa_hook streamListener{};
        bool loopStarted = false;
        std::atomic<bool> hasFailed{false};

        spa_video_info_raw sourceFormat{};
        RawFrame captureFrame;
        RawFrame pendingFrame;
        RawFrame encodingFrame;
        std::mutex frameMutex;
        bool pending = false;

        int fps = 60;
        int requestedWidth = 0;
        int requestedHeight = 0;
        int bitrateKbps = 12000;
        const AVCodec* codec = nullptr;
        AVCodecContext* encoder = nullptr;
        AVFrame* encodedFrame = nullptr;
        AVPacket* packet = nullptr;
        SwsContext* scaler = nullptr;
        int scaleWidth = 0;
        int scaleHeight = 0;
        AVPixelFormat scaleFormat = AV_PIX_FMT_NONE;
        int scaledWidth = 0;
        int scaledHeight = 0;
        bool keyFrameRequested = false;
        int64_t nextFramePts = 0;
        Clock::time_point nextEncodeAt{};
        Clock::time_point lastFrameTimestamp{};
    };

    VideoCapture::VideoCapture() = default;
    VideoCapture::~VideoCapture() = default;

    bool VideoCapture::start(int pipewireFd, uint32_t nodeId, int fps, int requestedWidth,
                             int requestedHeight, int bitrateKbps)
    {
        PipeWireFd fd{pipewireFd};
        impl_ = std::make_unique<Impl>();
        impl_->fps = fps > 0 ? std::min(fps, 60) : 60;
        impl_->requestedWidth = requestedWidth;
        impl_->requestedHeight = requestedHeight;
        impl_->bitrateKbps = bitrateKbps > 0 ? std::clamp(bitrateKbps, 500, 100000) : 12000;
        impl_->codec = avcodec_find_encoder_by_name("libx264");
        impl_->packet = av_packet_alloc();

        if (!impl_->codec || !impl_->packet)
            impl_->fail("could not load the FFmpeg libx264 encoder");
        else if (fd.value < 0 || nodeId == PW_ID_CORE || nodeId == PW_ID_ANY)
            impl_->fail("invalid PipeWire connection or screen node");
        else if (!impl_->connect(fd, nodeId))
        {
            impl_->fail("could not connect to the portal's PipeWire stream");
            impl_->disconnect();
        }
        return !impl_->hasFailed;
    }

    std::optional<VideoFrame> VideoCapture::nextFrame(bool forceKeyFrame)
    {
        return impl_ ? impl_->nextFrame(forceKeyFrame) : std::nullopt;
    }

    bool VideoCapture::failed() const
    {
        return impl_ && impl_->hasFailed;
    }
}
