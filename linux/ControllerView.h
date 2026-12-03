#pragma once

#include "OsmiumProtocol.h"

#include <QByteArray>
#include <QImage>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

class QAction;
class QLabel;
class QMenu;

class ControllerView : public QWidget
{
    Q_OBJECT

public:
    explicit ControllerView(QWidget* parent = nullptr);
    ~ControllerView() override;

    // Call from a single stream worker and stop that worker before destroying the view.
    // An empty packet advances the reordering and recovery timers during receive timeouts.
    bool decode(const std::vector<std::uint8_t>& packet);
    static bool supportsCodec(osmium::proto::VideoCodecId codec);
    void setPeerName(const QString& name);
    void setViewOnly(bool viewOnly);

signals:
    void inputPacket(const QByteArray& packet);
    void keyFrameNeeded();
    void viewClosed();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct Decoder;

    bool isViewOnly() const;
    void toggleFullscreen();
    QRectF videoRect() const;
    void presentFrame(QImage image);
    bool sendMousePosition(const QPointF& position, bool clampToVideo = false);
    void sendMouseButton(std::uint8_t button, bool down);
    bool handleKey(QKeyEvent* event);
    void sendInputState();
    void releaseInputs();

    template<typename Payload>
    void sendInput(osmium::proto::AppPacketType type, Payload payload, bool action = false);

    std::unique_ptr<Decoder> decoder_;
    std::mutex pendingFrameMutex_;
    QImage pendingFrame_;
    bool frameUpdateScheduled_ = false;
    QImage displayedFrame_;
    QWidget* toolbar_;
    QLabel* peerLabel_;
    QMenu* controlsMenu_;
    QAction* viewOnlyAction_;
    QAction* fullscreenAction_;
    QTimer toolbarHideTimer_;
    bool wasMaximized_ = false;
    bool enforcedViewOnly_ = false;
    bool localViewOnly_ = false;
    std::map<std::uint32_t, osmium::proto::InputKeyPayload> heldKeys_;
    std::uint8_t heldButtons_ = 0;
    std::uint16_t lastAction_ = 0;
    int idleInputSyncs_ = 0;
    QTimer inputSyncTimer_;
};
