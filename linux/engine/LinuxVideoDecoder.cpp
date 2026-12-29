#include "LinuxVideoDecoder.h"
#include "OsmiumProtocol.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_map>

namespace osmium::mobile {
namespace {
constexpr int kMaxDimension = 8192;
constexpr int kMaxPixels = 4096 * 4096;
constexpr size_t kMaxPacket = 16 * 1024 * 1024;

const AVCodec* FindDecoder(uint8_t id) {
    switch (static_cast<proto::VideoCodecId>(id)) {
    case proto::VideoCodecId::H264: return avcodec_find_decoder(AV_CODEC_ID_H264);
    case proto::VideoCodecId::HEVC: return avcodec_find_decoder(AV_CODEC_ID_HEVC);
    case proto::VideoCodecId::AV1:
        if (const auto* dav1d = avcodec_find_decoder_by_name("libdav1d")) return dav1d;
        return avcodec_find_decoder_by_name("libaom-av1");
    default: return nullptr;
    }
}

void FreePacket(AVPacket* packet) { av_packet_free(&packet); }
void FreeFrame(AVFrame* frame) { av_frame_free(&frame); }
} // namespace

class LinuxFrameSink {
public:
    LinuxFrameSink(LinuxFrameReady notify, void* context) : notify_(notify), context_(context) {}

    std::shared_ptr<LinuxPixelFrame> Acquire() {
        std::lock_guard lock(mutex_);
        if (spare_ && spare_.use_count() == 1) return std::move(spare_);
        return std::make_shared<LinuxPixelFrame>();
    }

    void Present(std::shared_ptr<LinuxPixelFrame> frame) {
        std::lock_guard lock(mutex_);
        if (!notify_) return;
        spare_ = std::move(frame_);
        frame_ = std::move(frame);
        notify_(context_);
    }

    std::shared_ptr<const LinuxPixelFrame> Copy() {
        std::lock_guard lock(mutex_);
        return frame_;
    }

    void Detach() {
        std::lock_guard lock(mutex_);
        frame_.reset();
        spare_.reset();
        notify_ = nullptr;
    }

private:
    std::mutex mutex_;
    LinuxFrameReady notify_;
    void* context_;
    std::shared_ptr<LinuxPixelFrame> frame_;
    std::shared_ptr<LinuxPixelFrame> spare_;
};

namespace {
std::mutex sinksMutex;
std::unordered_map<int64_t, std::shared_ptr<LinuxFrameSink>> sinks;
int64_t nextSink = 1;
} // namespace

int64_t RegisterLinuxFrameSink(LinuxFrameReady notify, void* context) {
    std::lock_guard lock(sinksMutex);
    const auto id = nextSink++;
    sinks.emplace(id, std::make_shared<LinuxFrameSink>(notify, context));
    return id;
}

std::shared_ptr<LinuxFrameSink> AcquireLinuxFrameSink(int64_t id) {
    std::lock_guard lock(sinksMutex);
    const auto sink = sinks.find(id);
    return sink == sinks.end() ? nullptr : sink->second;
}

void UnregisterLinuxFrameSink(int64_t id) {
    std::shared_ptr<LinuxFrameSink> sink;
    {
        std::lock_guard lock(sinksMutex);
        const auto node = sinks.extract(id);
        if (!node) return;
        sink = node.mapped();
    }
    sink->Detach();
}

std::shared_ptr<const LinuxPixelFrame> CopyLinuxPixelFrame(int64_t id) {
    const auto sink = AcquireLinuxFrameSink(id);
    return sink ? sink->Copy() : nullptr;
}

LinuxVideoDecoder::~LinuxVideoDecoder() { Release(); }

void LinuxVideoDecoder::SetSurface(std::shared_ptr<LinuxFrameSink> surface) {
    std::lock_guard lock(mutex_);
    if (surface_ == surface) return;
    surface_ = std::move(surface);
    hasSurface_.store(surface_ != nullptr);
    ClearPendingLocked();
    if (codec_) avcodec_flush_buffers(codec_);
    waitForKey_.store(true);
}

void LinuxVideoDecoder::Release() {
    std::lock_guard lock(mutex_);
    ResetLocked();
    surface_.reset();
    hasSurface_.store(false);
}

void LinuxVideoDecoder::ResetLocked() {
    ClearPendingLocked();
    av_frame_free(&latestFrame_);
    avcodec_free_context(&codec_);
    sws_freeContext(converter_);
    converter_ = nullptr;
    codecId_.store(0);
    waitForKey_.store(true);
}

bool LinuxVideoDecoder::OpenLocked(uint8_t codecId) {
    const auto* decoder = FindDecoder(codecId);
    if (!decoder) return false;
    codec_ = avcodec_alloc_context3(decoder);
    if (!codec_) return false;
    codec_->max_pixels = kMaxPixels;
    codec_->flags |= AV_CODEC_FLAG_LOW_DELAY;
    codec_->thread_type = FF_THREAD_SLICE;
    codec_->thread_count = 4;
    codec_->pkt_timebase = AVRational{1, 1000000};
    if (avcodec_open2(codec_, decoder, nullptr) < 0) {
        ResetLocked();
        return false;
    }
    codecId_.store(codecId);
    return true;
}

void LinuxVideoDecoder::RecoverCodec(bool hardRebuild) {
    std::lock_guard lock(mutex_);
    ClearPendingLocked();
    if (hardRebuild) ResetLocked();
    else if (codec_) avcodec_flush_buffers(codec_);
    waitForKey_.store(true);
}

uint32_t LinuxVideoDecoder::DecodeAndRender(const AssembledVideoFrame& frame, uint32_t& decodeUs,
                                          bool hasBacklog, uint64_t* renderedCaptureUs) {
    const auto start = std::chrono::steady_clock::now();
    decodeUs = 0;
    std::lock_guard lock(mutex_);
    if (!surface_ || frame.payload.empty() || frame.payload.size() > kMaxPacket) return 0;
    if (codecId_.load() != frame.codecId) ResetLocked();
    if (waitForKey_.load() && !frame.isKeyFrame) return 0;
    if (!codec_ && !OpenLocked(frame.codecId)) return 0;

    std::unique_ptr<AVPacket, decltype(&FreePacket)> packet(av_packet_alloc(), FreePacket);
    if (!packet || av_new_packet(packet.get(), static_cast<int>(frame.payload.size())) < 0) return 0;
    std::memcpy(packet->data, frame.payload.data(), frame.payload.size());
    packet->pts = static_cast<int64_t>(frame.captureTimeUs);
    if (frame.isKeyFrame) {
        packet->flags |= AV_PKT_FLAG_KEY;
        if (waitForKey_.exchange(false)) {
            ClearPendingLocked();
            avcodec_flush_buffers(codec_);
        }
    }
    if (avcodec_send_packet(codec_, packet.get()) < 0) {
        ClearPendingLocked();
        waitForKey_.store(true);
        return 0;
    }
    const uint32_t rendered = DrainLocked(renderedCaptureUs, hasBacklog && !frame.isKeyFrame);
    decodeUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    return rendered;
}

uint32_t LinuxVideoDecoder::DrainPendingOutput(uint32_t& decodeUs, uint64_t* renderedCaptureUs) {
    decodeUs = 0;
    std::lock_guard lock(mutex_);
    return codec_ && surface_ && !waitForKey_.load() ? DrainLocked(renderedCaptureUs) : 0;
}

void LinuxVideoDecoder::ClearPendingLocked() {
    if (latestFrame_) av_frame_unref(latestFrame_);
    pendingOutput_.store(false, std::memory_order_relaxed);
}

uint32_t LinuxVideoDecoder::DrainLocked(uint64_t* renderedCaptureUs, [[maybe_unused]] bool hasBacklog) {
    std::unique_ptr<AVFrame, decltype(&FreeFrame)> raw(av_frame_alloc(), FreeFrame);
    if (!raw) return 0;
    uint32_t rendered = 0;
    while (true) {
        const int result = avcodec_receive_frame(codec_, raw.get());
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
        if (result < 0) {
            waitForKey_.store(true);
            break;
        }
        if (raw->width <= 0 || raw->height <= 0 ||
            raw->width > kMaxDimension || raw->height > kMaxDimension ||
            raw->width * raw->height > kMaxPixels) continue;
#if defined(OSMIUM_LINUX_GAME)
        if (!latestFrame_) latestFrame_ = av_frame_alloc();
        if (latestFrame_) {
            av_frame_unref(latestFrame_);
            av_frame_move_ref(latestFrame_, raw.get());
            if (!pendingOutput_.exchange(true, std::memory_order_relaxed))
                pendingSince_ = std::chrono::steady_clock::now();
            continue;
        }
#endif
        if (PresentLocked(*raw, renderedCaptureUs)) ++rendered;
    }
#if defined(OSMIUM_LINUX_GAME)
    if (pendingOutput_.load(std::memory_order_relaxed) &&
        (!hasBacklog || width_.load() == 0 || waitForKey_.load() ||
         std::chrono::steady_clock::now() - pendingSince_ >= std::chrono::milliseconds(8))) {
        if (PresentLocked(*latestFrame_, renderedCaptureUs)) ++rendered;
        ClearPendingLocked();
    }
#endif
    return rendered;
}

bool LinuxVideoDecoder::PresentLocked(const AVFrame& raw, uint64_t* renderedCaptureUs) {
    converter_ = sws_getCachedContext(converter_, raw.width, raw.height,
        static_cast<AVPixelFormat>(raw.format), raw.width, raw.height,
        AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!converter_) return false;

    const int matrix = raw.colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709 :
        (raw.colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020 : SWS_CS_DEFAULT);
    const auto* coefficients = sws_getCoefficients(matrix);
    sws_setColorspaceDetails(converter_, coefficients, raw.color_range == AVCOL_RANGE_JPEG,
                             coefficients, 1, 0, 1 << 16, 1 << 16);
    auto frame = surface_->Acquire();
    frame->width = raw.width;
    frame->height = raw.height;
    const auto bytes = static_cast<size_t>(frame->width) * frame->height * 4;
    frame->rgba.resize(bytes + AV_INPUT_BUFFER_PADDING_SIZE);
    uint8_t* pixels[4] = {frame->rgba.data()};
    const int stride[4] = {raw.width * 4};
    if (sws_scale(converter_, raw.data, raw.linesize, 0, raw.height, pixels, stride) != raw.height)
        return false;
    width_.store(frame->width);
    height_.store(frame->height);
    if (renderedCaptureUs && raw.best_effort_timestamp > 0)
        *renderedCaptureUs = raw.best_effort_timestamp;
    surface_->Present(std::move(frame));
    return true;
}

bool LinuxHasAv1Decoder() { return FindDecoder(static_cast<uint8_t>(proto::VideoCodecId::AV1)); }
} // namespace osmium::mobile

extern "C" __attribute__((visibility("default"))) int32_t OsmiumLinux_IsAv1DecodeSupported() {
    return osmium::mobile::LinuxHasAv1Decoder();
}
