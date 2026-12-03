#include "PortalSession.h"

#include "OsmiumProtocol.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusUnixFileDescriptor>
#include <QMetaMethod>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <linux/input-event-codes.h>

using namespace Qt::StringLiterals;
namespace proto = osmium::proto;

namespace {

const auto portal = u"org.freedesktop.portal.Desktop"_s;
const auto desktop = u"/org/freedesktop/portal/desktop"_s;
const auto screenCast = u"org.freedesktop.portal.ScreenCast"_s;
const auto remoteDesktop = u"org.freedesktop.portal.RemoteDesktop"_s;
const auto requestInterface = u"org.freedesktop.portal.Request"_s;
const auto sessionInterface = u"org.freedesktop.portal.Session"_s;
constexpr quint32 keyboard = 1;
constexpr quint32 pointer = 2;
constexpr quint32 monitor = 1;
constexpr quint32 embeddedCursor = 2;
constexpr int wheelStep = 120;
constexpr std::array mouseButtons{BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_SIDE, BTN_EXTRA};

QString token()
{
    return u"osmium_"_s + QUuid::createUuid().toString(QUuid::Id128);
}

void closePath(const QDBusConnection& bus, const QString& path, const QString& interface)
{
    if (path.isEmpty()) return;
    auto call = QDBusMessage::createMethodCall(portal, path, interface, u"Close"_s);
    call.setAutoStartService(false);
    bus.send(call);
}

int evdevKey(quint16 vk, quint16 scan, bool extended)
{
    // The wire format uses Win32 virtual-key codes on all clients.
    constexpr std::array letters{KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H,
        KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S,
        KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
    constexpr std::array digits{KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    constexpr std::array keypad{KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5,
        KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9};
    constexpr std::array functionKeys{KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
        KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12, KEY_F13, KEY_F14, KEY_F15,
        KEY_F16, KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24};

    if (vk >= 'A' && vk <= 'Z') return letters[vk - 'A'];
    if (vk >= '0' && vk <= '9') return digits[vk - '0'];
    if (vk >= 0x60 && vk <= 0x69) return keypad[vk - 0x60];
    if (vk >= 0x70 && vk <= 0x87) return functionKeys[vk - 0x70];

    switch (vk) {
    case 0x08: return KEY_BACKSPACE;
    case 0x09: return KEY_TAB;
    case 0x0C: return KEY_KP5;
    case 0x0D: return extended ? KEY_KPENTER : KEY_ENTER;
    case 0x10: return scan == 0x36 ? KEY_RIGHTSHIFT : KEY_LEFTSHIFT;
    case 0x11: return extended ? KEY_RIGHTCTRL : KEY_LEFTCTRL;
    case 0x12: return extended ? KEY_RIGHTALT : KEY_LEFTALT;
    case 0x13: return KEY_PAUSE;
    case 0x14: return KEY_CAPSLOCK;
    case 0x15: return KEY_HANGEUL;
    case 0x19: return KEY_HANJA;
    case 0x1B: return KEY_ESC;
    case 0x1C: return KEY_HENKAN;
    case 0x1D: return KEY_MUHENKAN;
    case 0x20: return KEY_SPACE;
    case 0x21: return KEY_PAGEUP;
    case 0x22: return KEY_PAGEDOWN;
    case 0x23: return KEY_END;
    case 0x24: return KEY_HOME;
    case 0x25: return KEY_LEFT;
    case 0x26: return KEY_UP;
    case 0x27: return KEY_RIGHT;
    case 0x28: return KEY_DOWN;
    case 0x2C: return KEY_SYSRQ;
    case 0x2D: return KEY_INSERT;
    case 0x2E: return KEY_DELETE;
    case 0x2F: return KEY_HELP;
    case 0x5B: return KEY_LEFTMETA;
    case 0x5C: return KEY_RIGHTMETA;
    case 0x5D: return KEY_COMPOSE;
    case 0x5F: return KEY_SLEEP;
    case 0x6A: return KEY_KPASTERISK;
    case 0x6B: return KEY_KPPLUS;
    case 0x6C: return KEY_KPCOMMA;
    case 0x6D: return KEY_KPMINUS;
    case 0x6E: return KEY_KPDOT;
    case 0x6F: return KEY_KPSLASH;
    case 0x90: return KEY_NUMLOCK;
    case 0x91: return KEY_SCROLLLOCK;
    case 0xA0: return KEY_LEFTSHIFT;
    case 0xA1: return KEY_RIGHTSHIFT;
    case 0xA2: return KEY_LEFTCTRL;
    case 0xA3: return KEY_RIGHTCTRL;
    case 0xA4: return KEY_LEFTALT;
    case 0xA5: return KEY_RIGHTALT;
    case 0xA6: return KEY_BACK;
    case 0xA7: return KEY_FORWARD;
    case 0xA8: return KEY_REFRESH;
    case 0xA9: return KEY_STOP;
    case 0xAA: return KEY_SEARCH;
    case 0xAB: return KEY_BOOKMARKS;
    case 0xAC: return KEY_HOMEPAGE;
    case 0xAD: return KEY_MUTE;
    case 0xAE: return KEY_VOLUMEDOWN;
    case 0xAF: return KEY_VOLUMEUP;
    case 0xB0: return KEY_NEXTSONG;
    case 0xB1: return KEY_PREVIOUSSONG;
    case 0xB2: return KEY_STOPCD;
    case 0xB3: return KEY_PLAYPAUSE;
    case 0xB4: return KEY_MAIL;
    case 0xB5: return KEY_MEDIA;
    case 0xBA: return KEY_SEMICOLON;
    case 0xBB: return KEY_EQUAL;
    case 0xBC: return KEY_COMMA;
    case 0xBD: return KEY_MINUS;
    case 0xBE: return KEY_DOT;
    case 0xBF: return KEY_SLASH;
    case 0xC0: return KEY_GRAVE;
    case 0xDB: return KEY_LEFTBRACE;
    case 0xDC: return KEY_BACKSLASH;
    case 0xDD: return KEY_RIGHTBRACE;
    case 0xDE: return KEY_APOSTROPHE;
    case 0xE2: return KEY_102ND;
    default: return KEY_RESERVED;
    }
}

template<typename Payload>
bool readPacket(const QByteArray& packet, Payload& payload)
{
    if (packet.size() != static_cast<qsizetype>(sizeof(payload))) return false;
    std::memcpy(&payload, packet.constData(), sizeof(payload));
    return true;
}

} // namespace

PortalSession::PortalSession(QObject* parent)
    : QObject(parent), bus_(QDBusConnection::sessionBus())
{
    auto* service = new QDBusServiceWatcher(portal, bus_, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(service, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        if (stage_ == Stage::Idle) return;
        if (stage_ == Stage::Ready) close();
        else fail(tr("启动屏幕共享期间，桌面授权服务已停止。"));
    });
}

PortalSession::~PortalSession()
{
    reset();
}

void PortalSession::begin(bool allowInput, std::optional<QPoint> screenPosition)
{
    if (stage_ != Stage::Idle) return;
    senderPath_ = bus_.baseService();
    if (!bus_.isConnected() || !senderPath_.startsWith(u':')) {
        emit failed(tr("桌面 D-Bus 会话当前不可用。"));
        return;
    }
    senderPath_.remove(0, 1);
    senderPath_.replace(u'.', u'_');
    allowInput_ = allowInput;
    screenPosition_ = allowInput ? screenPosition : std::nullopt;
    const QString sessionToken = token();
    // Keep the predicted session path so a stop during CreateSession can still close it.
    sessionPath_ = desktop + u"/session/"_s + senderPath_ + u'/' + sessionToken;
    request(Stage::Creating, allowInput_ ? remoteDesktop : screenCast, u"CreateSession"_s,
            {}, {{u"session_handle_token"_s, sessionToken}});
}

void PortalSession::close()
{
    if (stage_ == Stage::Idle) return;
    reset();
    emit closed();
}

void PortalSession::fail(const QString& message)
{
    reset();
    emit failed(message);
}

void PortalSession::reset()
{
    ++generation_;
    closePath(bus_, requestPath_, requestInterface);
    unwatchRequest();
    if (!sessionPath_.isEmpty()) {
        releaseInputs();
        bus_.disconnect(portal, sessionPath_, sessionInterface, u"Closed"_s,
                        this, SLOT(sessionClosed(QVariantMap,QDBusMessage)));
        closePath(bus_, sessionPath_, sessionInterface);
        sessionPath_.clear();
    }
    stage_ = Stage::Idle;
    allowInput_ = false;
    screenPosition_.reset();
    devices_ = 0;
    nodeId_ = 0;
    logicalSize_ = {};
    heldKeys_.fill(0);
    heldButtons_.fill(false);
    lastAction_ = 0;
    scrollX_ = 0;
    scrollY_ = 0;
}

bool PortalSession::watchRequest(const QString& path)
{
    if (path.isEmpty() || !bus_.connect(portal, path, requestInterface, u"Response"_s,
                                       this, SLOT(requestResponse(uint,QVariantMap,QDBusMessage)))) {
        return false;
    }
    requestPath_ = path;
    return true;
}

void PortalSession::unwatchRequest()
{
    if (requestPath_.isEmpty()) return;
    bus_.disconnect(portal, requestPath_, requestInterface, u"Response"_s,
                    this, SLOT(requestResponse(uint,QVariantMap,QDBusMessage)));
    requestPath_.clear();
}

void PortalSession::request(Stage stage, const QString& interface, const QString& member,
                            QVariantList arguments, QVariantMap options)
{
    stage_ = stage;
    const QString requestToken = token();
    const QString expectedPath = desktop + u"/request/"_s + senderPath_ + u'/' + requestToken;
    // A portal can send Response before Qt dispatches the method reply.
    if (!watchRequest(expectedPath)) {
        fail(tr("无法接收桌面授权服务的响应。"));
        return;
    }

    options.insert(u"handle_token"_s, requestToken);
    arguments.append(options);
    auto call = QDBusMessage::createMethodCall(portal, desktop, interface, member);
    call.setArguments(arguments);
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, expectedPath, member, generation = generation_](QDBusPendingCallWatcher* completed) {
        const QDBusPendingReply<QDBusObjectPath> reply = *completed;
        completed->deleteLater();
        if (generation != generation_) {
            if (reply.isValid() && reply.value().path() != expectedPath) {
                closePath(bus_, reply.value().path(), requestInterface);
            }
            return;
        }
        if (requestPath_ != expectedPath) return;
        if (!reply.isValid()) {
            fail(tr("桌面授权请求 %1 失败。%2").arg(member, reply.error().message()));
            return;
        }
        const QString actualPath = reply.value().path();
        if (actualPath == expectedPath) return;
        unwatchRequest();
        if (!watchRequest(actualPath)) {
            closePath(bus_, actualPath, requestInterface);
            fail(tr("无法接收桌面授权服务的响应。"));
        }
    });
}

void PortalSession::requestResponse(uint response, const QVariantMap& results, const QDBusMessage& message)
{
    if (requestPath_ != message.path()) return;
    unwatchRequest();
    if (response != 0) {
        fail(response == 1 ? tr("已取消屏幕共享。") : tr("桌面授权服务拒绝了共享请求。"));
        return;
    }

    switch (stage_) {
    case Stage::Creating: {
        const QVariant handle = results.value(u"session_handle"_s);
        const QString path = handle.metaType() == QMetaType::fromType<QDBusObjectPath>()
            ? handle.value<QDBusObjectPath>().path() : handle.toString();
        if (!path.startsWith(desktop + u"/session/"_s)) {
            fail(tr("桌面授权服务返回了无效的共享会话。"));
            return;
        }
        sessionPath_ = path;
        if (!bus_.connect(portal, sessionPath_, sessionInterface, u"Closed"_s,
                          this, SLOT(sessionClosed(QVariantMap,QDBusMessage)))) {
            fail(tr("无法监听屏幕共享会话的状态。"));
            return;
        }
        if (allowInput_) {
            request(Stage::SelectingDevices, remoteDesktop, u"SelectDevices"_s,
                    {QVariant::fromValue(QDBusObjectPath(sessionPath_))}, {{u"types"_s, keyboard | pointer}});
        } else {
            selectSources();
        }
        break;
    }
    case Stage::SelectingDevices:
        selectSources();
        break;
    case Stage::SelectingSources:
        request(Stage::Starting, allowInput_ ? remoteDesktop : screenCast, u"Start"_s,
                {QVariant::fromValue(QDBusObjectPath(sessionPath_)), QString()});
        break;
    case Stage::Starting:
        openPipeWire(results);
        break;
    default:
        break;
    }
}

void PortalSession::sessionClosed(const QVariantMap&, const QDBusMessage& message)
{
    if (sessionPath_ != message.path()) return;
    bus_.disconnect(portal, sessionPath_, sessionInterface, u"Closed"_s,
                    this, SLOT(sessionClosed(QVariantMap,QDBusMessage)));
    sessionPath_.clear();
    close();
}

void PortalSession::selectSources()
{
    auto call = QDBusMessage::createMethodCall(portal, desktop, u"org.freedesktop.DBus.Properties"_s, u"Get"_s);
    call.setArguments({screenCast, u"AvailableCursorModes"_s});
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, generation = generation_](QDBusPendingCallWatcher* completed) {
        const QDBusPendingReply<QDBusVariant> reply = *completed;
        completed->deleteLater();
        if (generation != generation_) return;
        // KDE exposes separate output nodes for combined screen and input
        // sessions only when multiple sources are requested.
        QVariantMap options{{u"types"_s, monitor}, {u"multiple"_s, screenPosition_.has_value()}};
        if (reply.isValid() && (reply.value().variant().toUInt() & embeddedCursor)) {
            options.insert(u"cursor_mode"_s, embeddedCursor);
        }
        request(Stage::SelectingSources, screenCast, u"SelectSources"_s,
                {QVariant::fromValue(QDBusObjectPath(sessionPath_))}, options);
    });
}

void PortalSession::openPipeWire(const QVariantMap& results)
{
    const auto streams = results.value(u"streams"_s).value<QDBusArgument>();
    if (streams.currentSignature() != u"a(ua{sv})"_s) {
        fail(tr("桌面授权服务未返回屏幕画面。"));
        return;
    }
    QVariantMap properties;
    int matched = 0;
    streams.beginArray();
    while (!streams.atEnd()) {
        quint32 node = 0;
        QVariantMap details;
        streams.beginStructure();
        streams >> node >> details;
        streams.endStructure();
        const auto position = details.constFind(u"position"_s);
        if (screenPosition_ &&
            (position == details.constEnd() || qdbus_cast<QPoint>(position.value()) != *screenPosition_))
            continue;
        ++matched;
        nodeId_ = node;
        properties = details;
    }
    streams.endArray();
    if (matched != 1 || nodeId_ == 0) {
        fail(tr("桌面授权服务未返回所选屏幕。请检查显示器是否仍连接，然后重试。"));
        return;
    }
    // KDE may return one stream spanning the workspace when control is enabled on multiple monitors.
    // Its physical monitor streams include position metadata, which the workspace stream lacks.
    const QStringList desktopNames = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(u':');
    if (allowInput_ && desktopNames.contains(u"KDE"_s, Qt::CaseInsensitive) && !properties.contains(u"position"_s)) {
        fail(tr("KDE 在多屏下开启远程控制时会共享整个工作区。请选择仅查看并选中一块屏幕，或在只启用一块屏幕时再开启远程控制。"));
        return;
    }
    logicalSize_ = qdbus_cast<QSize>(properties.value(u"size"_s));
    devices_ = allowInput_ ? results.value(u"devices"_s).toUInt() & (keyboard | pointer) : 0;

    stage_ = Stage::Opening;
    auto call = QDBusMessage::createMethodCall(portal, desktop, screenCast, u"OpenPipeWireRemote"_s);
    call.setArguments({QVariant::fromValue(QDBusObjectPath(sessionPath_)), QVariantMap{}});
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, generation = generation_](QDBusPendingCallWatcher* completed) {
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *completed;
        completed->deleteLater();
        if (generation != generation_) return;
        if (!reply.isValid() || !reply.value().isValid()) {
            fail(tr("无法打开 PipeWire 屏幕画面。%1").arg(reply.error().message()));
            return;
        }
        if (!isSignalConnected(QMetaMethod::fromSignal(&PortalSession::ready))) {
            fail(tr("PipeWire 屏幕画面没有接收端。"));
            return;
        }
        const int fd = fcntl(reply.value().fileDescriptor(), F_DUPFD_CLOEXEC, 0);
        if (fd < 0) {
            fail(tr("无法复制 PipeWire 屏幕流的文件描述符。"));
            return;
        }
        stage_ = Stage::Ready;
        emit ready(fd, nodeId_);
    });
}

void PortalSession::notify(const QString& member, const QVariantList& arguments)
{
    QVariantList values{QVariant::fromValue(QDBusObjectPath(sessionPath_)), QVariantMap{}};
    values.append(arguments);
    auto call = QDBusMessage::createMethodCall(portal, desktop, remoteDesktop, member);
    call.setAutoStartService(false);
    call.setArguments(values);
    bus_.send(call);
}

void PortalSession::key(quint16 vk, int code, bool down)
{
    if (!(devices_ & keyboard) || vk >= heldKeys_.size()) return;
    int& held = heldKeys_[vk];
    if (down) {
        if (held || code == KEY_RESERVED) return;
        held = code;
    } else {
        if (!held) return;
        code = held;
        held = 0;
    }
    notify(u"NotifyKeyboardKeycode"_s, {code, quint32(down)});
}

void PortalSession::button(unsigned index, bool down)
{
    if (!(devices_ & pointer) || index >= heldButtons_.size() || heldButtons_[index] == down) return;
    heldButtons_[index] = down;
    notify(u"NotifyPointerButton"_s, {mouseButtons[index], quint32(down)});
}

void PortalSession::releaseInputs()
{
    for (quint16 vk = 0; vk < heldKeys_.size(); ++vk) key(vk, 0, false);
    for (unsigned i = 0; i < heldButtons_.size(); ++i) button(i, false);
}

bool PortalSession::acceptAction(quint8 flags, quint16 sequence)
{
    if (!(flags & proto::kAppFlagHasActionSeq)) return true;
    if (lastAction_ != 0 && static_cast<qint16>(sequence - lastAction_) <= 0) return false;
    lastAction_ = sequence;
    return true;
}

void PortalSession::input(const QByteArray& packet)
{
    if (stage_ != Stage::Ready || !devices_ || packet.size() < static_cast<qsizetype>(sizeof(proto::AppPacketHeader))) return;

    switch (static_cast<proto::AppPacketType>(packet[0])) {
    case proto::AppPacketType::InputKey: {
        proto::InputKeyPayload event;
        if (readPacket(packet, event) && acceptAction(event.hdr.flags, event.hdr.reserved)) {
            key(event.vkCode, evdevKey(event.vkCode, event.scanCode, event.isExtended != 0), event.isDown != 0);
        }
        break;
    }
    case proto::AppPacketType::InputMouseMove: {
        proto::InputMouseMovePayload event;
        if (!(devices_ & pointer) || !readPacket(packet, event)) return;
        const double x = event.xOrDeltaX;
        const double y = event.yOrDeltaY;
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        if (event.isAbsolute) {
            if (logicalSize_.isEmpty()) return;
            const auto scale = [](double fraction, int length) {
                return std::clamp(fraction * length, 0.0, static_cast<double>(length - 1));
            };
            notify(u"NotifyPointerMotionAbsolute"_s,
                   {nodeId_, scale(x, logicalSize_.width()), scale(y, logicalSize_.height())});
        } else {
            notify(u"NotifyPointerMotion"_s, {std::clamp(x, -32768.0, 32768.0), std::clamp(y, -32768.0, 32768.0)});
        }
        break;
    }
    case proto::AppPacketType::InputMouseButton: {
        proto::InputMouseButtonPayload event;
        if (readPacket(packet, event) && event.button > 0 && acceptAction(event.hdr.flags, event.hdr.reserved)) {
            button(event.button - 1u, event.isDown != 0);
        }
        break;
    }
    case proto::AppPacketType::InputMouseWheel: {
        proto::InputMouseWheelPayload event;
        if (!(devices_ & pointer) || !readPacket(packet, event) || !acceptAction(event.hdr.flags, event.hdr.reserved)) return;
        scrollX_ += event.deltaX;
        scrollY_ -= event.deltaY;
        const int x = scrollX_ / wheelStep;
        const int y = scrollY_ / wheelStep;
        scrollX_ %= wheelStep;
        scrollY_ %= wheelStep;
        if (x) notify(u"NotifyPointerAxisDiscrete"_s, {quint32(1), x});
        if (y) notify(u"NotifyPointerAxisDiscrete"_s, {quint32(0), y});
        break;
    }
    case proto::AppPacketType::InputStateSync: {
        proto::InputStateSyncPayload event;
        if (!readPacket(packet, event) || (lastAction_ != 0 && static_cast<qint16>(event.lastActionSeq - lastAction_) < 0)) return;
        for (quint16 vk = 0; vk < heldKeys_.size(); ++vk) {
            if (heldKeys_[vk] && !(event.heldKeys[vk / 8] & (1u << (vk % 8)))) key(vk, 0, false);
        }
        for (unsigned i = 0; i < heldButtons_.size(); ++i) {
            if (heldButtons_[i] && !(event.mouseButtons & (1u << i))) button(i, false);
        }
        break;
    }
    default:
        break;
    }
}
