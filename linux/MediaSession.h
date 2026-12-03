#pragma once

#include <array>
#include <deque>
#include <mutex>
#include <thread>

#include <QByteArray>
#include <QJsonArray>
#include <QObject>

#include "MobileTransport.h"

class ControllerView;

class MediaSession : public QObject
{
    Q_OBJECT

public:
    using Token = std::array<uint8_t, 16>;
    using Key = std::array<uint8_t, 32>;

    struct VideoProfile {
        int width = 1920;
        int height = 1080;
        int fps = 30;
    };

    explicit MediaSession(bool host, QObject* parent = nullptr);
    ~MediaSession() override;
    QJsonArray localCandidates();
    bool setKey(const Key& key);
    void start(const Token& token, const Key& tag, const QJsonArray& candidates,
               bool kcp, bool sameNetwork, int punchDelay, bool viewOnly,
               int pipewireFd, uint32_t nodeId, ControllerView* view, VideoProfile profile);
    void cancel();
    void sendInput(const QByteArray& packet);
    void requestKeyFrame();

signals:
    void streaming();
    void finished(const QString& error);
    void inputReceived(const QByteArray& packet);
    void inputPermission(bool allowed);

private:
    QString runHost(std::stop_token stop, const Key& tag, bool viewOnly, int pipewireFd, uint32_t nodeId);
    QString runController(std::stop_token stop, const Key& tag, ControllerView& view, const VideoProfile& profile);
    void drainInput();
    void sendStatus(int width, int height, int sourceWidth, int sourceHeight, int fps, int bitrate, bool viewOnly);

    bool host_;
    osmium::mobile::MobileTransport transport_;
    std::mutex inputMutex_;
    std::deque<QByteArray> input_;
    std::jthread worker_;
};
