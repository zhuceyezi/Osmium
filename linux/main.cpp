#include <algorithm>
#include <memory>
#include <utility>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <mbedtls/platform_util.h>
#include <unistd.h>

#include "ControllerView.h"
#include "MediaSession.h"
#include "MobileCrypto.h"
#include "PortalSession.h"
#include "Signaling.h"

using namespace osmium::mobile;

namespace {
constexpr auto protocolVersion = "1.3.0.0";

QString deviceNumber(QString value)
{
    value.remove(QRegularExpression(QStringLiteral("[^0-9]")));
    return value.size() >= 6 && value.size() <= 12 ? value : QString();
}

bool validSessionId(const QString& id)
{
    static const QRegularExpression hex(QStringLiteral("^[A-F0-9]{32}$"));
    return hex.match(id).hasMatch();
}

QByteArray unbase64(const QJsonValue& value)
{
    if (!value.isString() || value.toString().size() > 256) return {};
    return QByteArray::fromBase64(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
}

QByteArray tokenBytes(const MediaSession::Token& token)
{
    return QByteArray(reinterpret_cast<const char*>(token.data()), token.size());
}

QString newAccessCode()
{
    constexpr char alphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
    QString code;
    auto* random = QRandomGenerator::system();
    for (int i = 0; i < 6; ++i) code += QLatin1Char(alphabet[random->bounded(int(sizeof(alphabet) - 1))]);
    return code;
}
}

class OsmiumWindow final : public QWidget
{
public:
    explicit OsmiumWindow(const QUrl& endpoint) : signal_(endpoint), portal_(this)
    {
        setWindowTitle(tr("Osmium 远程桌面"));
        setMinimumWidth(470);

        auto* layout = new QVBoxLayout(this);
        auto* service = new QHBoxLayout;
        networkStatus_ = new QLabel;
        loginButton_ = new QPushButton(tr("登录"));
        service->addWidget(networkStatus_, 1);
        service->addWidget(loginButton_);
        layout->addLayout(service);

        auto* shareBox = new QGroupBox(tr("共享本机"));
        auto* shareForm = new QFormLayout(shareBox);
        deviceLabel_ = new QLabel;
        deviceLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        codeLabel_ = new QLabel;
        codeLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        allowInput_ = new QCheckBox(tr("允许对方使用键盘和鼠标"));
        allowInput_->setChecked(true);
        screen_ = new QComboBox;
        shareButton_ = new QPushButton(tr("共享本机"));
        shareForm->addRow(tr("设备 ID"), deviceLabel_);
        shareForm->addRow(tr("临时访问码"), codeLabel_);
        shareForm->addRow(allowInput_);
        shareForm->addRow(tr("屏幕"), screen_);
        shareForm->addRow(shareButton_);
        layout->addWidget(shareBox);

        auto* connectBox = new QGroupBox(tr("控制其他设备"));
        auto* connectForm = new QFormLayout(connectBox);
        target_ = new QLineEdit;
        target_->setMaxLength(24);
        target_->setPlaceholderText(tr("输入对方的设备 ID"));
        code_ = new QLineEdit;
        code_->setMaxLength(128);
        code_->setEchoMode(QLineEdit::Password);
        viewOnly_ = new QCheckBox(tr("仅观看"));
        connectButton_ = new QPushButton(tr("连接"));
        connectForm->addRow(tr("设备 ID"), target_);
        connectForm->addRow(tr("访问码"), code_);
        connectForm->addRow(viewOnly_);
        connectForm->addRow(connectButton_);
        layout->addWidget(connectBox);

        status_ = new QLabel;
        status_->setTextFormat(Qt::PlainText);
        status_->setWordWrap(true);
        status_->setMinimumHeight(status_->fontMetrics().lineSpacing() * 3);
        status_->setMaximumHeight(status_->minimumHeight());
        layout->addWidget(status_);

        timeout_.setSingleShot(true);
        bridgeRetry_.setInterval(4000);
        connect(&signal_, &Signaling::statusChanged, this, [this] {
            if (!signal_.registered() && (sharingRequested_ || attempt_))
                end(tr("信令连接中断，共享或远程连接已结束。"), true);
            if (signal_.authenticated() && status_->text() == tr("正在登录…"))
                status_->clear();
            refresh();
        });
        connect(&signal_, &Signaling::messageReceived, this, [this](const auto& message) { receive(message); });
        connect(&signal_, &Signaling::loginFailed, this, [this](const auto& message) { status_->setText(message); });
        connect(loginButton_, &QPushButton::clicked, this, [this] { login(); });
        connect(shareButton_, &QPushButton::clicked, this, [this] { toggleShare(); });
        connect(allowInput_, &QCheckBox::toggled, this, [this] { refresh(); });
        connect(qApp, &QGuiApplication::screenAdded, this, [this] { updateScreens(); });
        connect(qApp, &QGuiApplication::screenRemoved, this, [this] { updateScreens(); });
        connect(connectButton_, &QPushButton::clicked, this, [this] {
            if (attempt_) end(tr("连接已断开。"), true);
            else connectRemote();
        });
        connect(code_, &QLineEdit::returnPressed, this, [this] {
            if (connectButton_->isEnabled() && !attempt_) connectRemote();
        });
        connect(&portal_, &PortalSession::ready, this, [this](int fd, uint32_t node) {
            if (!sharingRequested_ || !signal_.registered()) {
                ::close(fd);
                return;
            }
            captureFd_ = fd;
            nodeId_ = node;
            accessCode_ = newAccessCode();
            signal_.setAllowRemote(true);
            status_->setText(tr("等待连接。请将设备 ID 和访问码发给控制端。"));
            refresh();
        });
        connect(&portal_, &PortalSession::failed, this, [this](const auto& message) {
            if (sharingRequested_) end(message, true);
        });
        connect(&portal_, &PortalSession::closed, this, [this] {
            if (sharingRequested_) end(tr("系统已关闭桌面共享。"), true);
        });
        connect(&timeout_, &QTimer::timeout, this, [this] { end(tr("等待对方响应超时。"), true); });
        connect(&bridgeRetry_, &QTimer::timeout, this, [this] {
            if (attempt_ && attempt_->phase == Phase::Bridge) signal_.send({
                {"type", "bridge_candidates"}, {"sessionId", attempt_->id},
                {"candidates", attempt_->candidates}, {"audioCandidates", QJsonArray{}},
                {"transportCaps", QJsonArray{"kcp-v1"}},
            });
        });
        updateScreens();
        signal_.start();
    }

    ~OsmiumWindow() override
    {
        closeSharing();
        media_.reset();
        view_.reset();
        signal_.stop();
    }

private:
    enum class Phase { Challenge, Proof, Bridge, Media, Closing };
    struct Attempt {
        QString id;
        QString peer;
        QByteArray accessCode;
        MediaSession::Token token{};
        MediaSession::Key tag{};
        std::unique_ptr<EcdhKeyPair> keys;
        QJsonArray candidates;
        Phase phase = Phase::Challenge;
        bool host = false;
        bool viewOnly = false;
        ~Attempt()
        {
            mbedtls_platform_zeroize(tag.data(), tag.size());
            mbedtls_platform_zeroize(accessCode.data(), accessCode.size());
        }
    };

    void refresh()
    {
        const bool online = signal_.registered();
        networkStatus_->setText(!online ? tr("正在连接信令服务…") :
            signal_.authenticated() ? tr("在线 · 已登录") : tr("在线"));
        loginButton_->setText(signal_.authenticated() ? tr("退出登录") : tr("登录"));
        loginButton_->setEnabled(online && !attempt_ && !signal_.loggingIn());
        deviceLabel_->setText(signal_.deviceId());
        codeLabel_->setText(accessCode_.isEmpty() ? tr("共享后生成") : accessCode_);
        allowInput_->setEnabled(!sharingRequested_ && !attempt_);
        screen_->setEnabled(useScreenSelector() && !sharingRequested_ && !attempt_);
        shareButton_->setEnabled(sharingRequested_ || (online && !attempt_));
        shareButton_->setText(sharingRequested_ ? tr("停止共享") : tr("共享本机"));
        const bool controller = attempt_ && !attempt_->host;
        const bool connectingAllowed = online && signal_.canControl() && !sharingRequested_ && !attempt_;
        target_->setEnabled(connectingAllowed);
        code_->setEnabled(connectingAllowed);
        viewOnly_->setEnabled(connectingAllowed);
        connectButton_->setEnabled(connectingAllowed || (controller && attempt_->phase != Phase::Closing));
        connectButton_->setText(controller ? tr("断开连接") : tr("连接"));
        if (online && !signal_.canControl() && !attempt_ && !sharingRequested_ && status_->text().isEmpty())
            status_->setText(tr("连接远程设备前，请使用 Osmium 登录密钥登录。"));
    }

    bool useScreenSelector() const
    {
        const auto desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':');
        return allowInput_->isChecked() && desktop.contains("KDE", Qt::CaseInsensitive) &&
            screen_->count() > 1;
    }

    void updateScreens()
    {
        const auto previous = screen_->currentText();
        screen_->clear();
        auto screens = QGuiApplication::screens();
        if (auto* primary = QGuiApplication::primaryScreen()) {
            screens.removeAll(primary);
            screens.prepend(primary);
        }
        for (auto* screen : screens) {
            screen_->addItem(screen->name(), QVariant::fromValue(screen));
        }
        const auto previousIndex = screen_->findText(previous);
        if (previousIndex >= 0) screen_->setCurrentIndex(previousIndex);
        refresh();
    }

    void login()
    {
        if (signal_.authenticated()) {
            signal_.logout();
            status_->clear();
            refresh();
            return;
        }
        bool accepted = false;
        const auto key = QInputDialog::getText(this, tr("登录 Osmium"), tr("登录密钥"),
                                               QLineEdit::Password, {}, &accepted);
        if (accepted && !key.trimmed().isEmpty()) {
            status_->setText(tr("正在登录…"));
            signal_.loginWithKey(key.trimmed());
        }
    }

    void toggleShare()
    {
        if (sharingRequested_) {
            end(tr("共享已停止。"), true);
            return;
        }
        sharingRequested_ = true;
        std::optional<QPoint> position;
        if (useScreenSelector()) {
            if (auto* screen = screen_->currentData().value<QScreen*>())
                position = screen->geometry().topLeft();
        }
        status_->setText(position ? tr("请在 KDE 授权窗口确认共享。") : tr("请在系统授权窗口确认共享。"));
        refresh();
        portal_.begin(allowInput_->isChecked(), position);
    }

    void closeSharing()
    {
        if (!std::exchange(sharingRequested_, false)) return;
        signal_.setAllowRemote(false);
        accessCode_.clear();
        if (captureFd_ >= 0) ::close(std::exchange(captureFd_, -1));
        portal_.close();
    }

    void connectRemote()
    {
        const auto peer = deviceNumber(target_->text());
        const auto code = code_->text().trimmed().toUpper().toUtf8();
        if (peer.isEmpty() || peer == signal_.deviceId() || code.isEmpty()) {
            status_->setText(tr("请输入对方的设备 ID 和访问码。"));
            return;
        }
        auto next = std::make_unique<Attempt>();
        next->keys = std::make_unique<EcdhKeyPair>();
        if (!RandomBytes(next->token.data(), next->token.size()) || !GenerateEcdhP256KeyPair(*next->keys)) {
            status_->setText(tr("无法生成会话密钥。"));
            return;
        }
        next->id = QString::fromLatin1(tokenBytes(next->token).toHex().toUpper());
        next->peer = peer;
        next->accessCode = code;
        next->viewOnly = viewOnly_->isChecked();
        attempt_ = std::move(next);
        code_->clear();
        signal_.send({
            {"type", "connect_request"}, {"sessionId", attempt_->id}, {"targetDeviceId", peer},
            {"clientName", signal_.deviceName()}, {"clientPublicKey", publicKey()},
            {"enableEncryption", true}, {"viewOnly", attempt_->viewOnly}, {"candidates", QJsonArray{}},
        });
        timeout_.start(20000);
        status_->setText(tr("正在联系被控端…"));
        refresh();
    }

    QString publicKey() const
    {
        const auto& key = attempt_->keys->pubSpkiDer;
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(key.data()), key.size()).toBase64());
    }

    void reject(const QString& id, const QString& peer, const QString& code, const QString& reason)
    {
        signal_.send({{"type", "connect_reject"}, {"sessionId", id}, {"targetClientDeviceId", peer},
                      {"code", code}, {"reason", reason}});
    }

    void receive(const QJsonObject& message)
    {
        const auto type = message["type"].toString();
        const auto id = message["sessionId"].toString().toUpper();
        if (type == "incoming_connect") {
            incoming(message, id);
            return;
        }
        if (!attempt_ || attempt_->phase == Phase::Closing || id != attempt_->id) return;
        if (type == "connect_challenge" && attempt_->phase == Phase::Challenge) {
            if (deviceNumber(message["hostDeviceId"].toString()) != attempt_->peer) return;
            auto nonce = unbase64(message["hostChallengeNonce"]);
            if (!message["enableEncryption"].toBool(true) || !derive(unbase64(message["hostPublicKey"]), nonce)) {
                end(tr("远程会话加密协商失败。"), true);
                return;
            }
            const auto& tag = attempt_->tag;
            publishCandidates("connect_auth", {
                {"targetDeviceId", attempt_->peer},
                {"authTag", QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(tag.data()), tag.size()).toBase64())},
            });
        } else if (type == "connect_auth" && attempt_->phase == Phase::Proof) {
            if (deviceNumber(message["clientDeviceId"].toString()) != attempt_->peer) return;
            const auto received = unbase64(message["authTag"]);
            unsigned difference = received.size() == qsizetype(attempt_->tag.size()) ? 0 : 1;
            if (!difference) {
                for (size_t i = 0; i < attempt_->tag.size(); ++i)
                    difference |= uint8_t(received.at(i)) ^ attempt_->tag[i];
            }
            if (difference) {
                reject(id, attempt_->peer, "INVALID_ACCESS_CODE", "Invalid remote access code");
                end(tr("对方提供的访问码无效。请重新开启共享。"), false);
                return;
            }
            publishCandidates("connect_auth_verified", {
                {"targetClientDeviceId", attempt_->peer}, {"hostVersion", protocolVersion},
            });
        } else if (type == "bridge_ready" && attempt_->phase == Phase::Bridge) {
            const auto peer = deviceNumber(message["peerDeviceId"].toString());
            if (!peer.isEmpty() && peer != attempt_->peer) return;
            startMedia(message);
        } else if (type == "connect_reject" || type == "session_end" || type == "relay_fallback") {
            const auto reason = message["reason"].toString().left(300);
            const auto code = message["code"].toString();
            end(type == "relay_fallback" ? tr("当前版本需要两台设备能通过局域网直连。") :
                code == "INVALID_ACCESS_CODE" ? tr("访问码错误。") :
                reason.isEmpty() ? tr("对方结束了连接。") : reason, false);
        }
    }

    void incoming(const QJsonObject& request, const QString& id)
    {
        const auto peer = deviceNumber(request["clientDeviceId"].toString());
        if (!validSessionId(id) || peer.isEmpty()) return;
        if (attempt_ && attempt_->id == id) return;
        if (!sharingRequested_ || captureFd_ < 0 || attempt_) {
            reject(id, peer, attempt_ ? "HOST_BUSY" : "REMOTE_DISABLED", "Linux host is not available");
            return;
        }
        if (!request["enableEncryption"].toBool(true) || request["webrtcRequested"].toBool() ||
            request["relayOnly"].toBool() || request["extendedDisplay"].toBool()) {
            reject(id, peer, "TRANSPORT_ERROR", "Linux host requires encrypted direct P2P");
            return;
        }
        auto next = std::make_unique<Attempt>();
        next->id = id;
        next->peer = peer;
        next->host = true;
        next->viewOnly = !allowInput_->isChecked() || request["viewOnlyRequested"].toBool();
        next->phase = Phase::Proof;
        next->accessCode = accessCode_.toLatin1();
        const auto token = QByteArray::fromHex(id.toLatin1());
        std::copy_n(reinterpret_cast<const uint8_t*>(token.data()), next->token.size(), next->token.data());
        next->keys = std::make_unique<EcdhKeyPair>();
        QByteArray nonce(16, Qt::Uninitialized);
        if (!RandomBytes(reinterpret_cast<uint8_t*>(nonce.data()), nonce.size()) || !GenerateEcdhP256KeyPair(*next->keys)) {
            reject(id, peer, "TRANSPORT_ERROR", "Could not generate session key");
            return;
        }
        attempt_ = std::move(next);
        const auto key = publicKey();
        if (!derive(unbase64(request["clientPublicKey"]), nonce)) {
            reject(id, peer, "TRANSPORT_ERROR", "Could not derive session key");
            attempt_.reset();
            media_.reset();
            return;
        }
        signal_.send({
            {"type", "connect_challenge"}, {"sessionId", id}, {"targetClientDeviceId", peer},
            {"hostPublicKey", key}, {"hostChallengeNonce", QString::fromLatin1(nonce.toBase64())},
            {"enableEncryption", true}, {"webrtcSupported", false},
        });
        timeout_.start(15000);
        status_->setText(tr("正在验证控制端的访问码…"));
        refresh();
    }

    bool derive(const QByteArray& peer, const QByteArray& nonce)
    {
        if (peer.isEmpty() || nonce.size() != 16) return false;
        MediaSession::Key key{};
        const bool derived = DeriveSessionMaterial(*attempt_->keys,
            reinterpret_cast<const uint8_t*>(peer.constData()), peer.size(), attempt_->token.data(),
            reinterpret_cast<const uint8_t*>(nonce.constData()), nonce.size(), attempt_->accessCode.constData(),
            key.data(), attempt_->tag.data(), attempt_->host);
        attempt_->keys.reset();
        mbedtls_platform_zeroize(attempt_->accessCode.data(), attempt_->accessCode.size());
        attempt_->accessCode.clear();
        if (derived) {
            media_ = std::make_unique<MediaSession>(attempt_->host);
            if (!media_->setKey(key)) media_.reset();
        }
        mbedtls_platform_zeroize(key.data(), key.size());
        return bool(media_);
    }

    void publishCandidates(const QString& type, QJsonObject payload)
    {
        attempt_->candidates = media_->localCandidates();
        if (attempt_->candidates.isEmpty()) {
            end(tr("无法初始化本机网络。"), true);
            return;
        }
        payload["type"] = type;
        payload["sessionId"] = attempt_->id;
        payload["candidates"] = attempt_->candidates;
        payload["audioCandidates"] = QJsonArray{};
        payload["transportCaps"] = QJsonArray{"kcp-v1"};
        attempt_->phase = Phase::Bridge;
        signal_.send(payload);
        timeout_.start(18000);
        bridgeRetry_.start();
        status_->setText(tr("正在建立局域网直连…"));
    }

    void startMedia(const QJsonObject& route)
    {
        const auto candidates = route["candidates"].toArray();
        if (candidates.isEmpty()) {
            end(tr("对方未提供直连地址。请确认两台设备在同一网络。"), true);
            return;
        }
        timeout_.stop();
        bridgeRetry_.stop();
        attempt_->phase = Phase::Media;
        const auto id = attempt_->id;
        if (!attempt_->host) {
            view_ = std::make_unique<ControllerView>();
            view_->setViewOnly(attempt_->viewOnly);
            connect(view_.get(), &ControllerView::inputPacket, media_.get(), &MediaSession::sendInput);
            connect(view_.get(), &ControllerView::keyFrameNeeded, media_.get(), &MediaSession::requestKeyFrame);
            connect(view_.get(), &ControllerView::viewClosed, this, [this, id] {
                if (attempt_ && attempt_->id == id) end(tr("连接已断开。"), true);
            });
            connect(media_.get(), &MediaSession::inputPermission, view_.get(), [this](bool allowed) {
                if (view_ && attempt_) view_->setViewOnly(attempt_->viewOnly || !allowed);
            }, Qt::QueuedConnection);
        } else {
            connect(media_.get(), &MediaSession::inputReceived, &portal_, [this, id](const QByteArray& packet) {
                if (attempt_ && attempt_->id == id && attempt_->phase == Phase::Media && sharingRequested_)
                    portal_.input(packet);
            }, Qt::QueuedConnection);
        }
        connect(media_.get(), &MediaSession::streaming, this, [this, id] {
            if (!attempt_ || attempt_->id != id || attempt_->phase != Phase::Media) return;
            if (view_) view_->show();
            status_->setText(attempt_->host ? tr("正在共享桌面。") : tr("远程桌面已连接。"));
            confirm(id);
            QTimer::singleShot(2000, this, [this, id] { confirm(id); });
        }, Qt::QueuedConnection);
        connect(media_.get(), &MediaSession::finished, this, [this, id](const auto& error) {
            if (!attempt_ || attempt_->id != id) return;
            if (attempt_->phase != Phase::Closing) {
                notifyEnd(!error.isEmpty());
                status_->setText(error.isEmpty() ? tr("远程会话已结束。") : error);
            }
            resetAttempt();
        }, Qt::QueuedConnection);
        media_->start(attempt_->token, attempt_->tag, candidates, route["kcpEnabled"].toBool(),
            route["samePublicNetwork"].toBool(), route["punchDelayMs"].toInt(),
            attempt_->viewOnly, attempt_->host ? std::exchange(captureFd_, -1) : -1, nodeId_, view_.get());
        mbedtls_platform_zeroize(attempt_->tag.data(), attempt_->tag.size());
    }

    void confirm(const QString& id)
    {
        if (attempt_ && attempt_->id == id && attempt_->phase == Phase::Media)
            signal_.send({{"type", "session_confirm"}, {"sessionId", id}});
    }

    void notifyEnd(bool failed)
    {
        if (!attempt_) return;
        signal_.send({{"type", "session_end"}, {"sessionId", attempt_->id}, {"targetDeviceId", attempt_->peer},
                      {"role", attempt_->host ? "host" : "client"}, {"failed", failed}, {"reason", "SESSION_END"}});
    }

    void end(const QString& message, bool notify)
    {
        if (attempt_ && attempt_->phase == Phase::Closing) return;
        timeout_.stop();
        bridgeRetry_.stop();
        if (notify) notifyEnd(false);
        closeSharing();
        status_->setText(message);
        if (attempt_ && attempt_->phase == Phase::Media) {
            attempt_->phase = Phase::Closing;
            media_->cancel();
            if (view_) view_->hide();
            refresh();
        } else {
            resetAttempt();
        }
    }

    void resetAttempt()
    {
        closeSharing();
        timeout_.stop();
        bridgeRetry_.stop();
        media_.reset();
        view_.reset();
        attempt_.reset();
        refresh();
    }

    Signaling signal_;
    PortalSession portal_;
    QTimer timeout_;
    QTimer bridgeRetry_;
    std::unique_ptr<Attempt> attempt_;
    std::unique_ptr<ControllerView> view_;
    std::unique_ptr<MediaSession> media_;
    QLabel* networkStatus_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* deviceLabel_ = nullptr;
    QLabel* codeLabel_ = nullptr;
    QPushButton* loginButton_ = nullptr;
    QPushButton* shareButton_ = nullptr;
    QPushButton* connectButton_ = nullptr;
    QLineEdit* target_ = nullptr;
    QLineEdit* code_ = nullptr;
    QCheckBox* allowInput_ = nullptr;
    QCheckBox* viewOnly_ = nullptr;
    QComboBox* screen_ = nullptr;
    QString accessCode_;
    uint32_t nodeId_ = 0;
    int captureFd_ = -1;
    bool sharingRequested_ = false;
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Osmium"));
    app.setApplicationVersion(QString::fromLatin1(protocolVersion));
    app.setDesktopFileName(QStringLiteral("io.github.OsmiumRemote.Osmium"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("io.github.OsmiumRemote.Osmium")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Osmium 原生 Linux 远程桌面"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption server(QStringLiteral("server"), QObject::tr("Osmium TLS 信令服务器"), QStringLiteral("URL"),
                              QStringLiteral("wss://osmium.fufu.skin"));
    parser.addOption(server);
    parser.process(app);
    const QUrl endpoint(parser.value(server));
    if (!endpoint.isValid() || endpoint.scheme() != "wss" || endpoint.host().isEmpty() ||
        !endpoint.userInfo().isEmpty() || endpoint.hasQuery() || endpoint.hasFragment()) {
        qCritical("Expected a wss:// Osmium signaling URL");
        return 2;
    }
    OsmiumWindow window(endpoint);
    window.show();
    return app.exec();
}
