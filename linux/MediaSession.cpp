#include "MediaSession.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>

#include <QJsonDocument>
#include <QJsonObject>

#include <mbedtls/platform_util.h>
#include <unistd.h>

#include "ControllerView.h"
#include "VideoCapture.h"

namespace proto = osmium::proto;
using Type = proto::AppPacketType;
using osmium::mobile::MobileTransport;

namespace {
constexpr int defaultFps = 30;
constexpr int defaultBitrate = 8000;

bool equalTag(const uint8_t* received, const MediaSession::Key& tag)
{
    unsigned difference = 0;
    for (size_t i = 0; i < tag.size(); ++i) difference |= received[i] ^ tag[i];
    return difference == 0;
}

struct SessionTag {
    MediaSession::Key bytes;
    ~SessionTag() { mbedtls_platform_zeroize(bytes.data(), bytes.size()); }
};

QJsonArray lanCandidates(const QJsonArray& candidates)
{
    QJsonArray lan;
    for (const auto& candidate : candidates) {
        const auto type = candidate.toObject()["type"].toString();
        if (type == "lan4" || type == "loopback" || type == "vpn4" || type == "vpn6")
            lan.append(candidate);
    }
    return lan;
}
}

MediaSession::MediaSession(bool host, QObject* parent) : QObject(parent), host_(host)
{
    if (host_) transport_.SetHostRole();
}

MediaSession::~MediaSession()
{
    cancel();
    if (worker_.joinable()) worker_.join();
}

QJsonArray MediaSession::localCandidates()
{
    std::string candidates;
    if (!transport_.InitializeAndProbeStun(nullptr, 0, candidates, false)) return {};
    return lanCandidates(QJsonDocument::fromJson(QByteArray::fromStdString(candidates)).array());
}

bool MediaSession::setKey(const Key& key)
{
    return transport_.SetSessionKey(key.data());
}

void MediaSession::start(const Token& token, const Key& tag, const QJsonArray& candidates,
                         bool kcp, bool sameNetwork, int punchDelay, bool viewOnly,
                         int pipewireFd, uint32_t nodeId, ControllerView* view, VideoProfile profile)
{
    const auto lan = lanCandidates(candidates);
    const auto peers = QJsonDocument(lan).toJson(QJsonDocument::Compact);
    auto auth = std::make_unique<SessionTag>();
    auth->bytes = tag;
    worker_ = std::jthread([this, token, auth = std::move(auth), peers, hasPeers = !lan.isEmpty(), kcp, sameNetwork,
                            punchDelay, viewOnly, pipewireFd, nodeId, view, profile](std::stop_token stop) {
        int route = 0;
        std::string activeEndpoint;
        transport_.SetPunchHint(punchDelay, sameNetwork);
        const bool punched = hasPeers && !stop.stop_requested() &&
            transport_.ConnectPeerP2P(token.data(), peers.constData(), 3200, route, activeEndpoint);
        QString error;
        if (!punched || stop.stop_requested()) {
            if (pipewireFd >= 0) ::close(pipewireFd);
            error = tr("局域网直连未建立。请确认两台设备在同一网络。");
        } else {
            transport_.SetKcpEnabled(kcp);
            if (host_) error = runHost(stop, auth->bytes, viewOnly, pipewireFd, nodeId);
            else error = runController(stop, auth->bytes, *view, profile);
            proto::AppPacketHeader disconnect{};
            transport_.SendEncrypted(Type::Disconnect, &disconnect, sizeof(disconnect));
        }
        transport_.Close();
        emit finished(stop.stop_requested() ? QString() : error);
    });
}

void MediaSession::cancel()
{
    worker_.request_stop();
}

void MediaSession::sendInput(const QByteArray& packet)
{
    if (packet.size() < qsizetype(sizeof(proto::AppPacketHeader))) return;
    std::lock_guard lock(inputMutex_);
    if (!input_.empty() && uint8_t(packet.front()) == uint8_t(Type::InputMouseMove) &&
        uint8_t(input_.back().front()) == uint8_t(Type::InputMouseMove) &&
        packet.size() == qsizetype(sizeof(proto::InputMouseMovePayload))) {
        proto::InputMouseMovePayload move;
        std::memcpy(&move, packet.constData(), sizeof(move));
        if (move.isAbsolute) {
            input_.back() = packet;
            return;
        }
    }
    if (input_.size() < 256) input_.push_back(packet);
}

void MediaSession::requestKeyFrame()
{
    proto::AppPacketHeader packet{};
    packet.type = uint8_t(Type::VideoIdrRequest);
    sendInput(QByteArray(reinterpret_cast<const char*>(&packet), sizeof(packet)));
}

void MediaSession::drainInput()
{
    std::deque<QByteArray> outgoing;
    {
        std::lock_guard lock(inputMutex_);
        outgoing.swap(input_);
    }
    for (const auto& packet : outgoing)
        transport_.SendEncrypted(Type(uint8_t(packet.front())), packet.constData(), packet.size());
}

QString MediaSession::runHost(std::stop_token stop, const Key& tag, bool viewOnly, int pipewireFd, uint32_t nodeId)
{
    osmium::linuxhost::VideoCapture video;
    std::vector<uint8_t> packet;
    proto::AuthRequestPayload profile{};
    bool verified = false;
    auto replyAuth = [this](bool allowed) {
        proto::AuthResponsePayload reply{};
        reply.hdr.flags = allowed ? proto::kPeerCapInputStateSync : 0;
        reply.accepted = allowed;
        reply.errorCode = allowed ? 0 : 403;
        std::strcpy(reply.message, allowed ? "Authenticated" : "Invalid remote access code");
        transport_.SendEncrypted(Type::AuthResponse, &reply, sizeof(reply));
    };

    const auto deadline = MobileTransport::NowMillis() + 5500;
    while (!stop.stop_requested() && MobileTransport::NowMillis() < deadline) {
        const auto result = transport_.ReceiveEncrypted(packet, 25);
        if (result < 0) break;
        if (!result || packet.size() != sizeof(profile) || packet.front() != uint8_t(Type::AuthRequest))
            continue;
        std::memcpy(&profile, packet.data(), sizeof(profile));
        verified = equalTag(profile.authTag, tag);
        mbedtls_platform_zeroize(profile.authTag, sizeof(profile.authTag));
        if (!verified) replyAuth(false);
        break;
    }
    if (!verified || stop.stop_requested()) {
        if (pipewireFd >= 0) ::close(pipewireFd);
        return tr("等待受控会话认证超时，或访问码验证失败。");
    }

    transport_.SetPeerCaps(profile.hdr.flags);
    const int fps = profile.desiredFps > 0 ? std::clamp(profile.desiredFps, 10, 60) : defaultFps;
    const int bitrate = profile.desiredBitrateKbps > 0 ? std::clamp(profile.desiredBitrateKbps, 1500, 15000) : defaultBitrate;
    if (!video.start(pipewireFd, nodeId, fps, profile.desiredWidth, profile.desiredHeight, bitrate))
        return tr("无法启动 PipeWire 采集或 H.264 编码。");
    replyAuth(true);
    replyAuth(true);

    uint32_t frameId = 0;
    uint32_t announcedWidth = 0, announcedHeight = 0;
    uint32_t announcedSourceWidth = 0, announcedSourceHeight = 0;
    bool forceKeyFrame = true;
    auto lastKeyRequest = uint64_t{0};
    auto lastReceived = MobileTransport::NowMillis();
    const auto captureDeadline = lastReceived + 8000;
    std::vector<uint8_t> outgoing(sizeof(proto::VideoChunkHeader) + proto::kMaxWanVideoChunkPayload);
    while (!stop.stop_requested()) {
        const auto result = transport_.ReceiveEncrypted(packet, 5);
        if (result < 0) break;
        const auto now = MobileTransport::NowMillis();
        if (result && packet.size() >= sizeof(proto::AppPacketHeader)) {
            lastReceived = now;
            const auto type = Type(packet.front());
            if (type == Type::Disconnect) break;
            if (type == Type::Ping && packet.size() >= sizeof(proto::PingPongPayload)) {
                proto::PingPongPayload pong;
                std::memcpy(&pong, packet.data(), sizeof(pong));
                pong.hdr.flags &= ~proto::kPingFlagHasTelemetry;
                pong.hostTimeUs = MobileTransport::NowMicros();
                transport_.SendEncrypted(Type::Pong, &pong, sizeof(pong));
            } else if (type == Type::AuthRequest && packet.size() == sizeof(profile)) {
                if (equalTag(packet.data() + offsetof(proto::AuthRequestPayload, authTag), tag))
                    replyAuth(true);
                mbedtls_platform_zeroize(packet.data() + offsetof(proto::AuthRequestPayload, authTag), tag.size());
            } else if (type == Type::VideoIdrRequest || type == Type::VideoKeyChunkNack) {
                if (now - lastKeyRequest >= 300) {
                    forceKeyFrame = true;
                    lastKeyRequest = now;
                }
            } else if (!viewOnly && packet.size() <= sizeof(proto::InputStateSyncPayload) &&
                (type == Type::InputKey || type == Type::InputMouseMove || type == Type::InputMouseButton ||
                 type == Type::InputMouseWheel || type == Type::InputStateSync)) {
                emit inputReceived(QByteArray(reinterpret_cast<const char*>(packet.data()), packet.size()));
            }
        }
        if (video.failed() || (frameId == 0 && now >= captureDeadline))
            return tr("未能从 KDE 获取桌面画面。");
        if (now - lastReceived > 12000)
            return tr("控制端已离线。");

        auto frame = video.nextFrame(forceKeyFrame);
        if (!frame || frame->bytes.empty()) continue;
        forceKeyFrame = false;
        constexpr size_t chunkSize = proto::kMaxWanVideoChunkPayload;
        const auto count = (frame->bytes.size() + chunkSize - 1) / chunkSize;
        if (count > 8192) {
            forceKeyFrame = true;
            continue;
        }
        if (frame->width != announcedWidth || frame->height != announcedHeight ||
            frame->sourceWidth != announcedSourceWidth || frame->sourceHeight != announcedSourceHeight) {
            sendStatus(frame->width, frame->height, frame->sourceWidth, frame->sourceHeight, fps, bitrate, viewOnly);
            announcedWidth = frame->width;
            announcedHeight = frame->height;
            announcedSourceWidth = frame->sourceWidth;
            announcedSourceHeight = frame->sourceHeight;
        }

        proto::VideoChunkHeader header{};
        header.frameId = ++frameId;
        header.totalChunks = static_cast<uint16_t>(count);
        header.codecId = uint8_t(proto::VideoCodecId::H264);
        header.isKeyFrame = frame->keyFrame;
        header.width = frame->width;
        header.height = frame->height;
        header.captureTimeUs = frame->captureTimeUs;
        for (size_t i = 0; i < count && !stop.stop_requested(); ++i) {
            header.chunkIndex = static_cast<uint16_t>(i);
            const auto offset = i * chunkSize;
            const auto size = std::min(chunkSize, frame->bytes.size() - offset);
            std::memcpy(outgoing.data(), &header, sizeof(header));
            std::memcpy(outgoing.data() + sizeof(header), frame->bytes.data() + offset, size);
            if (!transport_.SendEncrypted(Type::VideoChunk, outgoing.data(), sizeof(header) + size) && frame->keyFrame)
                forceKeyFrame = true;
            if (i % 8 == 7 && i + 1 < count)
                std::this_thread::sleep_for(std::chrono::microseconds(350));
        }
        if (frameId == 1) emit streaming();
    }
    return {};
}

QString MediaSession::runController(std::stop_token stop, const Key& tag, ControllerView& view,
                                    const VideoProfile& profile)
{
    std::string authError;
    if (transport_.AuthenticateClient(tag.data(), profile.width, profile.height, profile.fps, defaultBitrate,
                                      int(proto::VideoCodecId::H264), 0, 4500, authError) != 1)
        return tr("远端未完成传输认证，请检查访问码。");

    uint64_t lastPing = 0;
    auto lastReceived = MobileTransport::NowMillis();
    const auto videoDeadline = lastReceived + 12000;
    bool firstFrame = false;
    std::vector<uint8_t> packet;
    while (!stop.stop_requested()) {
        drainInput();
        const auto result = transport_.ReceiveEncrypted(packet, 10);
        if (result < 0) break;
        const auto now = MobileTransport::NowMillis();
        if (result && packet.size() >= sizeof(proto::AppPacketHeader)) {
            lastReceived = now;
            switch (Type(packet.front())) {
            case Type::Disconnect:
                return {};
            case Type::VideoChunk:
            case Type::VideoFecChunk:
                if (view.decode(packet) && !firstFrame) {
                    firstFrame = true;
                    emit streaming();
                }
                break;
            case Type::HostStatusJson: {
                constexpr auto header = sizeof(proto::AppPacketHeader);
                const auto json = QJsonDocument::fromJson(QByteArray(
                    reinterpret_cast<const char*>(packet.data() + header), packet.size() - header)).object();
                if (json["inputAllowed"].isBool()) emit inputPermission(json["inputAllowed"].toBool());
                break;
            }
            case Type::Pong:
                if (packet.size() >= sizeof(proto::PingPongPayload)) {
                    proto::PingPongPayload pong;
                    std::memcpy(&pong, packet.data(), sizeof(pong));
                    const auto micros = MobileTransport::NowMicros();
                    if (pong.timestampUs <= micros && micros - pong.timestampUs < 5000000)
                        transport_.RecordRttMs((micros - pong.timestampUs) / 1000);
                }
                break;
            default:
                break;
            }
        } else {
            view.decode({});
        }
        if (!firstFrame && now >= videoDeadline) return tr("连接已建立，但未收到可解码的画面。");
        if (now - lastReceived > 12000) return tr("被控端已离线。");
        if (now - lastPing >= 1000) {
            proto::PingPongPayload ping{};
            ping.timestampUs = MobileTransport::NowMicros();
            transport_.SendEncrypted(Type::Ping, &ping, sizeof(ping));
            lastPing = now;
        }
    }
    return {};
}

void MediaSession::sendStatus(int width, int height, int sourceWidth, int sourceHeight,
                              int fps, int bitrate, bool viewOnly)
{
    const QJsonArray displays{QJsonObject{{"index", 0}, {"width", sourceWidth}, {"height", sourceHeight},
                                          {"refreshRate", fps}, {"isPrimary", true}}};
    const QJsonObject status{
        {"platform", "linux"}, {"inputAllowed", !viewOnly}, {"activeDisplayIndex", 0},
        {"nativeWidth", sourceWidth}, {"nativeHeight", sourceHeight}, {"streamWidth", width},
        {"streamHeight", height}, {"fps", fps}, {"bitrateKbps", bitrate}, {"displays", displays},
        {"hdr", false}, {"micPlayback", false}, {"speakerMuteSupported", false},
        {"allowPrivacyScreen", false}, {"privacyScreenActive", false},
    };
    QByteArray packet(sizeof(proto::AppPacketHeader), '\0');
    packet += QJsonDocument(status).toJson(QJsonDocument::Compact);
    transport_.SendEncrypted(Type::HostStatusJson, packet.constData(), packet.size());
}
