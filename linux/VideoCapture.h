#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace osmium::linuxhost
{
    struct VideoFrame
    {
        std::vector<uint8_t> bytes;
        uint16_t width;
        uint16_t height;
        bool keyFrame;
        uint64_t captureTimeUs;
        uint32_t sourceWidth;
        uint32_t sourceHeight;
    };

    class VideoCapture
    {
    public:
        VideoCapture();
        ~VideoCapture();

        // Takes ownership of the portal's PipeWire connection, including on failure.
        bool start(int pipewireFd, uint32_t nodeId, int fps, int requestedWidth,
                   int requestedHeight, int bitrateKbps);

        // Called from the media worker. Returns immediately when no frame is due.
        std::optional<VideoFrame> nextFrame(bool forceKeyFrame);
        bool failed() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
