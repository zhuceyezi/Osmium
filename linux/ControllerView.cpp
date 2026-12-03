#include "ControllerView.h"

#include "VideoDecodeGate.h"
#include "VideoReassembler.h"

#include <QAction>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyle>
#include <QWheelEvent>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

#include <linux/input-event-codes.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <limits>
#include <utility>

namespace proto = osmium::proto;
using osmium::mobile::AssembledVideoFrame;

namespace
{
    constexpr std::size_t maxFrameBytes = 16 * 1024 * 1024;
    constexpr std::int64_t maxFramePixels = 7680LL * 4320;
    constexpr std::size_t maxQueuedFrames = 32;
    constexpr int toolbarHeight = 46;
    constexpr int fullscreenRevealHeight = 8;
    constexpr int peerLabelWidth = 220;
    constexpr QKeyCombination fullscreenShortcut(Qt::Key_F11);
    constexpr QKeyCombination disconnectShortcut(Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, Qt::Key_Q);

    const AVCodec* softwareDecoder(proto::VideoCodecId codec)
    {
        switch (codec)
        {
        case proto::VideoCodecId::H264: return avcodec_find_decoder_by_name("h264");
        case proto::VideoCodecId::HEVC: return avcodec_find_decoder_by_name("hevc");
        case proto::VideoCodecId::AV1:
            if (const AVCodec* decoder = avcodec_find_decoder_by_name("libdav1d")) return decoder;
            return avcodec_find_decoder_by_name("libaom-av1");
        }
        return nullptr;
    }

    template<typename Header>
    bool validVideoPacket(const Header& header, std::size_t payloadSize)
    {
        return header.frameId != 0 && header.totalChunks != 0 &&
            payloadSize <= proto::kMaxRelayVideoChunkPayload &&
            static_cast<std::size_t>(header.totalChunks) * payloadSize <= maxFrameBytes &&
            header.width > 0 && header.height > 0 &&
            static_cast<std::int64_t>(header.width) * header.height <= maxFramePixels;
    }

    struct WindowsKey
    {
        std::uint16_t virtualKey = 0;
        std::uint16_t scanCode = 0;
        bool extended = false;
    };

    // XKB reports evdev keycodes with an offset of eight on Wayland and X11.
    // Map physical keys so that a change of modifiers cannot alter the key that gets released.
    constexpr auto evdevKeys = [] {
        std::array<WindowsKey, KEY_F24 + 1> keys{};
        const auto set = [&keys](unsigned key, WindowsKey mapping) { keys[key] = mapping; };
        constexpr std::array<unsigned, 26> letters{KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G,
            KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S,
            KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
        for (std::uint16_t index = 0; index < letters.size(); ++index)
        {
            const auto key = static_cast<std::uint16_t>(letters[index]);
            set(key, {static_cast<std::uint16_t>('A' + index), key});
        }
        for (std::uint16_t index = 0; index < 9; ++index)
        {
            const auto key = static_cast<std::uint16_t>(KEY_1 + index);
            set(key, {static_cast<std::uint16_t>('1' + index), key});
        }
        set(KEY_0, {'0', KEY_0});
        for (std::uint16_t index = 0; index < 10; ++index)
        {
            const auto key = static_cast<std::uint16_t>(KEY_F1 + index);
            set(key, {static_cast<std::uint16_t>(0x70 + index), key});
        }
        for (std::uint16_t index = 0; index < 12; ++index)
        {
            set(KEY_F13 + index, {static_cast<std::uint16_t>(0x7C + index)});
        }
        set(KEY_F11, {0x7A, 0x57});
        set(KEY_F12, {0x7B, 0x58});
        set(KEY_ESC, {0x1B, 0x01});
        set(KEY_BACKSPACE, {0x08, 0x0E});
        set(KEY_TAB, {0x09, 0x0F});
        set(KEY_ENTER, {0x0D, 0x1C});
        set(KEY_SPACE, {0x20, 0x39});
        set(KEY_CAPSLOCK, {0x14, 0x3A});
        set(KEY_SCROLLLOCK, {0x91, 0x46});
        set(KEY_NUMLOCK, {0x90, 0x45, true});
        set(KEY_SYSRQ, {0x2C, 0x37, true});
        set(KEY_PAUSE, {0x13, 0x45});
        set(KEY_LEFTSHIFT, {0xA0, 0x2A});
        set(KEY_RIGHTSHIFT, {0xA1, 0x36});
        set(KEY_LEFTCTRL, {0xA2, 0x1D});
        set(KEY_RIGHTCTRL, {0xA3, 0x1D, true});
        set(KEY_LEFTALT, {0xA4, 0x38});
        set(KEY_RIGHTALT, {0xA5, 0x38, true});
        set(KEY_LEFTMETA, {0x5B, 0x5B, true});
        set(KEY_RIGHTMETA, {0x5C, 0x5C, true});
        set(KEY_COMPOSE, {0x5D, 0x5D, true});
        set(KEY_MENU, {0x5D, 0x5D, true});
        set(KEY_INSERT, {0x2D, 0x52, true});
        set(KEY_DELETE, {0x2E, 0x53, true});
        set(KEY_HOME, {0x24, 0x47, true});
        set(KEY_END, {0x23, 0x4F, true});
        set(KEY_PAGEUP, {0x21, 0x49, true});
        set(KEY_PAGEDOWN, {0x22, 0x51, true});
        set(KEY_LEFT, {0x25, 0x4B, true});
        set(KEY_UP, {0x26, 0x48, true});
        set(KEY_RIGHT, {0x27, 0x4D, true});
        set(KEY_DOWN, {0x28, 0x50, true});
        set(KEY_SEMICOLON, {0xBA, 0x27});
        set(KEY_EQUAL, {0xBB, 0x0D});
        set(KEY_COMMA, {0xBC, 0x33});
        set(KEY_MINUS, {0xBD, 0x0C});
        set(KEY_DOT, {0xBE, 0x34});
        set(KEY_SLASH, {0xBF, 0x35});
        set(KEY_GRAVE, {0xC0, 0x29});
        set(KEY_LEFTBRACE, {0xDB, 0x1A});
        set(KEY_BACKSLASH, {0xDC, 0x2B});
        set(KEY_RIGHTBRACE, {0xDD, 0x1B});
        set(KEY_APOSTROPHE, {0xDE, 0x28});
        set(KEY_102ND, {0xE2, 0x56});
        constexpr std::array<std::uint16_t, 10> keypad{KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3,
            KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9};
        for (std::uint16_t index = 0; index < keypad.size(); ++index)
        {
            set(keypad[index], {static_cast<std::uint16_t>(0x60 + index), keypad[index]});
        }
        set(KEY_KPASTERISK, {0x6A, 0x37});
        set(KEY_KPPLUS, {0x6B, 0x4E});
        set(KEY_KPMINUS, {0x6D, 0x4A});
        set(KEY_KPDOT, {0x6E, 0x53});
        set(KEY_KPSLASH, {0x6F, 0x35, true});
        set(KEY_KPENTER, {0x0D, 0x1C, true});
        return keys;
    }();

    WindowsKey windowsKey(const QKeyEvent& event)
    {
        constexpr std::uint32_t xkbOffset = 8;
        const auto scanCode = event.nativeScanCode();
        if (scanCode >= xkbOffset && scanCode - xkbOffset < evdevKeys.size())
        {
            const WindowsKey key = evdevKeys[scanCode - xkbOffset];
            if (key.virtualKey) return key;
        }

        // Synthetic Qt events can have no native keycode.
        const int key = event.key();
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
        {
            return {static_cast<std::uint16_t>(key)};
        }
        if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        {
            return {static_cast<std::uint16_t>(0x70 + key - Qt::Key_F1)};
        }
        switch (key)
        {
        case Qt::Key_Escape: return evdevKeys[KEY_ESC];
        case Qt::Key_Backspace: return evdevKeys[KEY_BACKSPACE];
        case Qt::Key_Tab:
        case Qt::Key_Backtab: return evdevKeys[KEY_TAB];
        case Qt::Key_Return: return evdevKeys[KEY_ENTER];
        case Qt::Key_Enter: return evdevKeys[KEY_KPENTER];
        case Qt::Key_Space: return evdevKeys[KEY_SPACE];
        case Qt::Key_Control: return evdevKeys[KEY_LEFTCTRL];
        case Qt::Key_Shift: return evdevKeys[KEY_LEFTSHIFT];
        case Qt::Key_Alt: return evdevKeys[KEY_LEFTALT];
        case Qt::Key_AltGr: return evdevKeys[KEY_RIGHTALT];
        case Qt::Key_Meta: return evdevKeys[KEY_LEFTMETA];
        case Qt::Key_Left: return evdevKeys[KEY_LEFT];
        case Qt::Key_Right: return evdevKeys[KEY_RIGHT];
        case Qt::Key_Up: return evdevKeys[KEY_UP];
        case Qt::Key_Down: return evdevKeys[KEY_DOWN];
        case Qt::Key_Home: return evdevKeys[KEY_HOME];
        case Qt::Key_End: return evdevKeys[KEY_END];
        case Qt::Key_PageUp: return evdevKeys[KEY_PAGEUP];
        case Qt::Key_PageDown: return evdevKeys[KEY_PAGEDOWN];
        case Qt::Key_Insert: return evdevKeys[KEY_INSERT];
        case Qt::Key_Delete: return evdevKeys[KEY_DELETE];
        default: return {};
        }
    }

    std::uint8_t mouseButton(Qt::MouseButton button)
    {
        switch (button)
        {
        case Qt::LeftButton: return 1;
        case Qt::MiddleButton: return 2;
        case Qt::RightButton: return 3;
        case Qt::BackButton: return 4;
        case Qt::ForwardButton: return 5;
        default: return 0;
        }
    }
}

struct ControllerView::Decoder
{
    osmium::mobile::VideoReassembler reassembler;
    osmium::VideoDecodeGate<AssembledVideoFrame> gate;
    std::deque<AssembledVideoFrame> queue;
    AVCodecContext* context = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* decoded = av_frame_alloc();
    AVFrame* latest = av_frame_alloc();
    SwsContext* scaler = nullptr;
    std::uint64_t lastPurge = 0;
    std::uint64_t lastKeyFrameRequest = 0;
    bool sawVideo = false;

    ~Decoder()
    {
        sws_freeContext(scaler);
        av_frame_free(&latest);
        av_frame_free(&decoded);
        av_packet_free(&packet);
        avcodec_free_context(&context);
    }

    void push(const std::vector<std::uint8_t>& data, std::uint64_t now)
    {
        if (data.empty()) return;

        AssembledVideoFrame frame;
        bool assembled = false;
        switch (static_cast<proto::AppPacketType>(data.front()))
        {
        case proto::AppPacketType::VideoChunk:
        {
            proto::VideoChunkHeader header;
            if (data.size() <= sizeof(header)) return;
            std::memcpy(&header, data.data(), sizeof(header));
            const std::size_t payloadSize = data.size() - sizeof(header);
            if (!validVideoPacket(header, payloadSize)) return;
            assembled = reassembler.PushChunk(&header, data.data() + sizeof(header), payloadSize, now, frame);
            break;
        }
        case proto::AppPacketType::VideoFecChunk:
        {
            proto::VideoFecHeader header;
            if (data.size() <= sizeof(header)) return;
            std::memcpy(&header, data.data(), sizeof(header));
            const std::size_t payloadSize = data.size() - sizeof(header);
            if (!validVideoPacket(header, payloadSize)) return;
            assembled = reassembler.PushParity(&header, data.data() + sizeof(header), payloadSize, now, frame);
            break;
        }
        default:
            return;
        }
        if (!sawVideo)
        {
            sawVideo = true;
            lastKeyFrameRequest = now;
        }
        if (!assembled) return;

        if (queue.size() >= maxQueuedFrames)
        {
            queue.clear();
            gate.Reset();
        }
        gate.Enqueue(queue, std::move(frame));
    }

    bool submit(const AssembledVideoFrame& frame)
    {
        const auto codecId = static_cast<proto::VideoCodecId>(frame.codecId);
        const AVCodec* codec = softwareDecoder(codecId);
        if (!codec || !packet || !decoded || !latest) return false;
        if (!context || context->codec != codec)
        {
            if (!frame.isKeyFrame) return false;
            avcodec_free_context(&context);
            context = avcodec_alloc_context3(codec);
            if (!context) return false;
            context->flags |= AV_CODEC_FLAG_LOW_DELAY;
            context->thread_type = FF_THREAD_SLICE;
            context->thread_count = 2;
            context->max_pixels = maxFramePixels;
            if (avcodec_open2(context, codec, nullptr) < 0)
            {
                avcodec_free_context(&context);
                return false;
            }
        }
        if (frame.isKeyFrame) avcodec_flush_buffers(context);
        if (av_new_packet(packet, static_cast<int>(frame.payload.size())) < 0) return false;
        std::memcpy(packet->data, frame.payload.data(), frame.payload.size());
        packet->flags = frame.isKeyFrame ? AV_PKT_FLAG_KEY : 0;
        const int sent = avcodec_send_packet(context, packet);
        av_packet_unref(packet);
        if (sent < 0) return false;

        int received;
        while ((received = avcodec_receive_frame(context, decoded)) >= 0)
        {
            av_frame_unref(latest);
            av_frame_move_ref(latest, decoded);
        }
        return received == AVERROR(EAGAIN);
    }

    QImage nextImage()
    {
        if (!latest || !latest->data[0]) return {};
        const int width = latest->width;
        const int height = latest->height;
        scaler = sws_getCachedContext(scaler, width, height, static_cast<AVPixelFormat>(latest->format),
            width, height, AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        if (!scaler)
        {
            av_frame_unref(latest);
            return {};
        }

        int matrix = width >= 1280 || height > 576 ? SWS_CS_ITU709 : SWS_CS_DEFAULT;
        switch (latest->colorspace)
        {
        case AVCOL_SPC_BT709: matrix = SWS_CS_ITU709; break;
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M: matrix = SWS_CS_ITU601; break;
        case AVCOL_SPC_SMPTE240M: matrix = SWS_CS_SMPTE240M; break;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL: matrix = SWS_CS_BT2020; break;
        default: break;
        }
        const int* coefficients = sws_getCoefficients(matrix);
        sws_setColorspaceDetails(scaler, coefficients, latest->color_range == AVCOL_RANGE_JPEG,
            coefficients, 1, 0, 1 << 16, 1 << 16);

        QImage image(width, height, QImage::Format_RGBX8888);
        if (!image.isNull())
        {
            std::uint8_t* destination[4] = {image.bits()};
            const int stride[4] = {static_cast<int>(image.bytesPerLine())};
            if (sws_scale(scaler, latest->data, latest->linesize, 0, height, destination, stride) != height)
                image = {};
        }
        av_frame_unref(latest);
        return image;
    }
};

ControllerView::ControllerView(QWidget* parent)
    : QWidget(parent), decoder_(std::make_unique<Decoder>()), toolbar_(new QWidget(this)),
      peerLabel_(new QLabel(toolbar_)), controlsMenu_(new QMenu(toolbar_)),
      viewOnlyAction_(controlsMenu_->addAction(tr("仅观看"))),
      fullscreenAction_(controlsMenu_->addAction(tr("全屏视图")))
{
    setWindowTitle(tr("Osmium 远程桌面"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(400, 200);

    toolbar_->setObjectName(QStringLiteral("sessionToolbar"));
    toolbar_->setFixedHeight(toolbarHeight);
    toolbar_->setAttribute(Qt::WA_NoMousePropagation);
    toolbar_->installEventFilter(this);
    toolbar_->setStyleSheet(QStringLiteral(
        "QWidget#sessionToolbar { background: palette(window); border-bottom: 1px solid palette(mid); }"));
    auto* layout = new QHBoxLayout(toolbar_);
    layout->setContentsMargins(12, 0, 12, 1);
    layout->setSpacing(8);

    const QIcon logo = windowIcon();
    if (!logo.isNull())
    {
        auto* brandIcon = new QLabel(toolbar_);
        brandIcon->setPixmap(logo.pixmap(QSize(17, 17), devicePixelRatioF()));
        layout->addWidget(brandIcon);
    }
    QFont peerFont = peerLabel_->font();
    peerFont.setWeight(QFont::DemiBold);
    peerLabel_->setFont(peerFont);
    peerLabel_->setTextFormat(Qt::PlainText);
    peerLabel_->setMaximumWidth(peerLabelWidth);
    peerLabel_->setText(tr("远程桌面"));
    layout->addWidget(peerLabel_);
    layout->addStretch();

    auto* controls = new QPushButton(tr("控制中心"), toolbar_);
    controls->setIcon(QIcon::fromTheme(QStringLiteral("view-media-equalizer"),
        style()->standardIcon(QStyle::SP_FileDialogDetailedView)));
    controls->setIconSize(QSize(14, 14));
    controls->setFixedHeight(28);
    controls->setMinimumWidth(108);
    controls->setFocusPolicy(Qt::NoFocus);
    controls->setStyleSheet(QStringLiteral(
        "QPushButton { border: 0; border-radius: 6px; background: palette(button); padding: 0 9px; }"
        "QPushButton:hover, QPushButton:pressed { background: palette(midlight); }"));
    layout->addWidget(controls);

    controlsMenu_->setMinimumWidth(228);
    viewOnlyAction_->setCheckable(true);
    connect(viewOnlyAction_, &QAction::triggered, this, [this](bool checked) {
        if (checked) releaseInputs();
        localViewOnly_ = checked;
    });
    fullscreenAction_->setShortcut(fullscreenShortcut);
    fullscreenAction_->setAutoRepeat(false);
    addAction(fullscreenAction_);
    connect(fullscreenAction_, &QAction::triggered, this, &ControllerView::toggleFullscreen);

    controlsMenu_->addSeparator();
    auto* disconnectAction = controlsMenu_->addAction(tr("断开远程连接"));
    disconnectAction->setShortcut(disconnectShortcut);
    disconnectAction->setAutoRepeat(false);
    addAction(disconnectAction);
    connect(disconnectAction, &QAction::triggered, this, &ControllerView::close);

    connect(controls, &QPushButton::clicked, this, [this, controls] {
        const QPoint anchor(controls->width() - controlsMenu_->sizeHint().width(), controls->height());
        controlsMenu_->popup(controls->mapToGlobal(anchor));
    });
    connect(controlsMenu_, &QMenu::aboutToShow, this, [this, controls] {
        releaseInputs();
        toolbarHideTimer_.stop();
        controls->setDown(true);
    });
    connect(controlsMenu_, &QMenu::aboutToHide, this, [this, controls] {
        controls->setDown(false);
        if (isFullScreen()) toolbarHideTimer_.start();
    });
    toolbarHideTimer_.setSingleShot(true);
    toolbarHideTimer_.setInterval(350);
    connect(&toolbarHideTimer_, &QTimer::timeout, this, [this] {
        if (isFullScreen() && !toolbar_->underMouse() && !controlsMenu_->isVisible())
            toolbar_->hide();
    });

    resize(960, 540);
    inputSyncTimer_.setInterval(250);
    connect(&inputSyncTimer_, &QTimer::timeout, this, &ControllerView::sendInputState);
}

ControllerView::~ControllerView() = default;

bool ControllerView::supportsCodec(proto::VideoCodecId codec)
{
    return softwareDecoder(codec) != nullptr;
}

bool ControllerView::decode(const std::vector<std::uint8_t>& packet)
{
    const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now - decoder_->lastPurge >= 100)
    {
        decoder_->reassembler.PurgeStale(now, 0);
        decoder_->lastPurge = now;
    }
    decoder_->push(packet, now);

    AssembledVideoFrame frame;
    std::uint32_t dropped = 0;
    while (decoder_->gate.SelectNext(decoder_->queue, now, dropped, frame))
    {
        if (!decoder_->submit(frame))
        {
            decoder_->queue.clear();
            decoder_->gate.Reset();
            break;
        }
    }
    if (decoder_->sawVideo && decoder_->gate.waitingForKeyframe && now - decoder_->lastKeyFrameRequest >= 500)
    {
        decoder_->lastKeyFrameRequest = now;
        emit keyFrameNeeded();
    }
    QImage image = decoder_->nextImage();
    if (image.isNull()) return false;
    presentFrame(std::move(image));
    return true;
}

void ControllerView::presentFrame(QImage image)
{
    {
        const std::lock_guard lock(pendingFrameMutex_);
        pendingFrame_ = std::move(image);
        if (frameUpdateScheduled_) return;
        frameUpdateScheduled_ = true;
    }
    QMetaObject::invokeMethod(this, [this] {
        {
            const std::lock_guard lock(pendingFrameMutex_);
            displayedFrame_ = std::move(pendingFrame_);
            frameUpdateScheduled_ = false;
        }
        update();
    }, Qt::QueuedConnection);
}

QRectF ControllerView::videoRect() const
{
    if (displayedFrame_.isNull()) return {};
    const qreal top = isFullScreen() ? 0 : toolbarHeight;
    const QSizeF stage(width(), height() - top);
    const QSizeF target = QSizeF(displayedFrame_.size()).scaled(stage, Qt::KeepAspectRatio);
    return QRectF(QPointF((stage.width() - target.width()) / 2,
                         top + (stage.height() - target.height()) / 2), target);
}

void ControllerView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (displayedFrame_.isNull())
    {
        painter.setPen(Qt::white);
        QRect stage = rect();
        if (!isFullScreen()) stage.setTop(toolbarHeight);
        painter.drawText(stage, Qt::AlignCenter, tr("正在等待远程画面…"));
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(videoRect(), displayedFrame_);
}

void ControllerView::setPeerName(const QString& name)
{
    const QString peer = name.trimmed();
    const QString label = peer.isEmpty() ? tr("远程桌面") : peer;
    const QString shown = peerLabel_->fontMetrics().elidedText(label, Qt::ElideRight, peerLabelWidth);
    peerLabel_->setText(shown);
    peerLabel_->setToolTip(shown == label ? QString() : label.toHtmlEscaped());
    setWindowTitle(peer.isEmpty() ? tr("Osmium 远程桌面") : tr("%1 - Osmium").arg(peer));
}

bool ControllerView::isViewOnly() const
{
    return enforcedViewOnly_ || localViewOnly_;
}

void ControllerView::setViewOnly(bool viewOnly)
{
    if (viewOnly && !isViewOnly()) releaseInputs();
    enforcedViewOnly_ = viewOnly;
    viewOnlyAction_->setEnabled(!enforcedViewOnly_);
    viewOnlyAction_->setChecked(isViewOnly());
}

bool ControllerView::event(QEvent* event)
{
    switch (event->type())
    {
    case QEvent::WindowDeactivate:
        releaseInputs();
        break;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    {
        auto* key = static_cast<QKeyEvent*>(event);
        if (event->type() == QEvent::ShortcutOverride &&
            (key->keyCombination() == fullscreenShortcut || key->keyCombination() == disconnectShortcut))
            break;
        if (!isViewOnly() && !displayedFrame_.isNull() && handleKey(key))
            return true;
        break;
    }
    default:
        break;
    }
    return QWidget::event(event);
}

bool ControllerView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == toolbar_ && isFullScreen())
    {
        if (event->type() == QEvent::Enter) toolbarHideTimer_.stop();
        if (event->type() == QEvent::Leave && !controlsMenu_->isVisible()) toolbarHideTimer_.start();
    }
    return QWidget::eventFilter(watched, event);
}

void ControllerView::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() != QEvent::WindowStateChange) return;
    const Qt::WindowStates oldState = static_cast<QWindowStateChangeEvent*>(event)->oldState();
    const bool fullscreen = isFullScreen();
    if (oldState.testFlag(Qt::WindowFullScreen) == fullscreen) return;

    releaseInputs();
    toolbarHideTimer_.stop();
    if (fullscreen) wasMaximized_ = oldState.testFlag(Qt::WindowMaximized);
    toolbar_->setVisible(!fullscreen);
    fullscreenAction_->setText(fullscreen ? tr("退出全屏") : tr("全屏视图"));
    update();
}

void ControllerView::toggleFullscreen()
{
    if (!isFullScreen()) showFullScreen();
    else if (wasMaximized_) showMaximized();
    else showNormal();
}

void ControllerView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    toolbar_->resize(event->size().width(), toolbarHeight);
}

void ControllerView::closeEvent(QCloseEvent* event)
{
    releaseInputs();
    inputSyncTimer_.stop();
    QWidget::closeEvent(event);
    emit viewClosed();
}

void ControllerView::focusOutEvent(QFocusEvent* event)
{
    releaseInputs();
    QWidget::focusOutEvent(event);
}

bool ControllerView::handleKey(QKeyEvent* event)
{
    const WindowsKey mapping = windowsKey(*event);
    if (!mapping.virtualKey) return false;
    event->accept();
    if (event->type() == QEvent::ShortcutOverride) return true;

    const std::uint32_t physicalKey = event->nativeScanCode() ? event->nativeScanCode() : 0x10000U + mapping.virtualKey;
    const auto held = heldKeys_.find(physicalKey);
    if (event->type() == QEvent::KeyPress)
    {
        if (event->isAutoRepeat() && held == heldKeys_.end()) return true;
        proto::InputKeyPayload packet{};
        packet.vkCode = mapping.virtualKey;
        packet.scanCode = mapping.scanCode;
        packet.isDown = 1;
        packet.isExtended = mapping.extended;
        if (held == heldKeys_.end()) heldKeys_.emplace(physicalKey, packet);
        else packet = held->second;
        sendInput(proto::AppPacketType::InputKey, packet, true);
    }
    else if (!event->isAutoRepeat() && held != heldKeys_.end())
    {
        proto::InputKeyPayload packet = held->second;
        heldKeys_.erase(held);
        packet.isDown = 0;
        sendInput(proto::AppPacketType::InputKey, packet, true);
    }
    return true;
}

bool ControllerView::sendMousePosition(const QPointF& position, bool clampToVideo)
{
    const QRectF target = videoRect();
    if (target.isEmpty() || (!clampToVideo && !target.contains(position))) return false;

    proto::InputMouseMovePayload packet{};
    packet.isAbsolute = 1;
    packet.xOrDeltaX = static_cast<float>(std::clamp(
        (position.x() - target.left()) / std::max(1.0, target.width() - 1), 0.0, 1.0));
    packet.yOrDeltaY = static_cast<float>(std::clamp(
        (position.y() - target.top()) / std::max(1.0, target.height() - 1), 0.0, 1.0));
    sendInput(proto::AppPacketType::InputMouseMove, packet);
    return true;
}

void ControllerView::mouseMoveEvent(QMouseEvent* event)
{
    if (isFullScreen() && !toolbar_->isVisible() && heldButtons_ == 0 &&
        event->position().y() < fullscreenRevealHeight)
    {
        toolbar_->show();
        event->accept();
        return;
    }
    if (!isViewOnly() && sendMousePosition(event->position(), heldButtons_ != 0)) event->accept();
    else event->ignore();
}

void ControllerView::mousePressEvent(QMouseEvent* event)
{
    const auto button = mouseButton(event->button());
    if (!isViewOnly() && button && sendMousePosition(event->position()))
    {
        setFocus(Qt::MouseFocusReason);
        sendMouseButton(button, true);
        event->accept();
    }
    else event->ignore();
}

void ControllerView::mouseReleaseEvent(QMouseEvent* event)
{
    const auto button = mouseButton(event->button());
    if (!isViewOnly() && button && (heldButtons_ & (1U << (button - 1))))
    {
        sendMousePosition(event->position(), true);
        sendMouseButton(button, false);
        event->accept();
    }
    else event->ignore();
}

void ControllerView::sendMouseButton(std::uint8_t button, bool down)
{
    const auto bit = static_cast<std::uint8_t>(1U << (button - 1));
    if (down) heldButtons_ |= bit;
    else heldButtons_ &= static_cast<std::uint8_t>(~bit);
    proto::InputMouseButtonPayload packet{};
    packet.button = button;
    packet.isDown = down;
    sendInput(proto::AppPacketType::InputMouseButton, packet, true);
}

void ControllerView::wheelEvent(QWheelEvent* event)
{
    const QPoint angle = event->angleDelta();
    const QPoint delta = angle.isNull() ? event->pixelDelta() : angle;
    if (isViewOnly() || delta.isNull() || !sendMousePosition(event->position()))
    {
        event->ignore();
        return;
    }
    const auto narrow = [](int value) {
        return static_cast<std::int16_t>(std::clamp(value, static_cast<int>(std::numeric_limits<std::int16_t>::min()),
            static_cast<int>(std::numeric_limits<std::int16_t>::max())));
    };
    proto::InputMouseWheelPayload packet{};
    packet.deltaX = narrow(delta.x());
    packet.deltaY = narrow(delta.y());
    sendInput(proto::AppPacketType::InputMouseWheel, packet, true);
    event->accept();
}

void ControllerView::releaseInputs()
{
    if (heldKeys_.empty() && heldButtons_ == 0) return;
    for (const auto& [key, held] : heldKeys_)
    {
        auto packet = held;
        packet.isDown = 0;
        sendInput(proto::AppPacketType::InputKey, packet, true);
    }
    heldKeys_.clear();
    for (std::uint8_t button = 1; button <= 5; ++button)
    {
        if (heldButtons_ & (1U << (button - 1))) sendMouseButton(button, false);
    }
    sendInputState();
}

void ControllerView::sendInputState()
{
    proto::InputStateSyncPayload packet{};
    packet.lastActionSeq = lastAction_;
    packet.mouseButtons = heldButtons_;
    for (const auto& [key, held] : heldKeys_)
    {
        packet.heldKeys[held.vkCode / 8] |= static_cast<std::uint8_t>(1U << (held.vkCode % 8));
    }
    sendInput(proto::AppPacketType::InputStateSync, packet);
    if (heldKeys_.empty() && heldButtons_ == 0 && --idleInputSyncs_ <= 0) inputSyncTimer_.stop();
}

template<typename Payload>
void ControllerView::sendInput(proto::AppPacketType type, Payload payload, bool action)
{
    payload.hdr.type = static_cast<std::uint8_t>(type);
    if (action)
    {
        if (++lastAction_ == 0) ++lastAction_;
        payload.hdr.flags = proto::kAppFlagHasActionSeq;
        payload.hdr.reserved = lastAction_;
        if (type == proto::AppPacketType::InputKey || type == proto::AppPacketType::InputMouseButton)
        {
            idleInputSyncs_ = 3;
            if (!inputSyncTimer_.isActive()) inputSyncTimer_.start();
        }
    }
    emit inputPacket(QByteArray(reinterpret_cast<const char*>(&payload), sizeof(payload)));
}
