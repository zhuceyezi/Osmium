#include <algorithm>
#include <memory>
#include <utility>

#include <QApplication>
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCommandLineParser>
#include <QIcon>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScreen>
#include <QSessionManager>
#include <QSettings>
#include <QTimer>

#include <mbedtls/platform_util.h>
#include <unistd.h>

#include "ControllerView.h"
#include "DesktopIntegration.h"
#include "DesktopShell.h"
#include "EmailLoginDialog.h"
#include "MediaSession.h"
#include "MobileCrypto.h"
#include "OAuthLoginDialog.h"
#include "PortalSession.h"
#include "QrLoginDialog.h"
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

class OsmiumWindow final : public DesktopShell
{
public:
    explicit OsmiumWindow(const QUrl& endpoint, DesktopIntegration& desktop, bool openAccount = false)
        : DesktopShell(endpoint), desktop_(desktop), signal_(endpoint), portal_(this)
    {
        QSettings settings;
        allowInput_->setChecked(settings.value(QStringLiteral("ui/allowInput"), true).toBool());
        verification_->setCurrentIndex(settings.value(QStringLiteral("ui/localApproval"), false).toBool() ? 1 : 0);
        const auto resolution = resolution_->findData(settings.value(QStringLiteral("ui/resolution")).toSize());
        if (resolution >= 0) resolution_->setCurrentIndex(resolution);
        const auto fps = frameRate_->findData(settings.value(QStringLiteral("ui/frameRate")).toInt());
        if (fps >= 0) frameRate_->setCurrentIndex(fps);

        timeout_.setSingleShot(true);
        bridgeRetry_.setInterval(4000);
        connect(&desktop_, &DesktopIntegration::showRequested, this, [this](bool account) {
            reveal(account);
        });
        connect(&desktop_, &DesktopIntegration::quitRequested, this, [this] {
            quitting_ = true;
            end(tr("正在退出 Osmium。"), true);
            QCoreApplication::quit();
        });
        connect(qApp, &QGuiApplication::commitDataRequest, this, [this] { quitting_ = true; });
        connect(&signal_, &Signaling::statusChanged, this, [this] {
            if (!signal_.registered() && (sharingRequested_ || attempt_))
                end(tr("信令连接中断，共享或远程连接已结束。"), true);
            if (signal_.authenticated() && !accountWasAuthenticated_)
                postStatus(tr("已登录 Osmium。"));
            accountWasAuthenticated_ = signal_.authenticated();
            refresh();
        });
        connect(&signal_, &Signaling::messageReceived, this, [this](const auto& message) { receive(message); });
        connect(&signal_, &Signaling::loginFailed, this, [this](const auto& message) { postStatus(message); });
        connect(loginButton_, &QPushButton::clicked, this, [this] { login(); });
        connect(qrLoginButton_, &QPushButton::clicked, this, [this] { openLogin<QrLoginDialog>(); });
        connect(emailLoginButton_, &QPushButton::clicked, this, [this] { openLogin<EmailLoginDialog>(); });
        connect(oauthLoginButton_, &QPushButton::clicked, this, [this] { openLogin<OAuthLoginDialog>(); });
        connect(loginKey_, &QLineEdit::returnPressed, this, [this] {
            if (loginButton_->isEnabled()) login();
        });
        connect(shareButton_, &QPushButton::clicked, this, [this] { toggleShare(); });
        connect(showCode_, &QPushButton::toggled, this, [this] { refreshAccessCode(); });
        connect(refreshCode_, &QPushButton::clicked, this, [this] {
            if (accessCode_.isEmpty() || attempt_) return;
            accessCode_ = newAccessCode();
            showCode_->setChecked(false);
            refreshAccessCode();
        });
        connect(copyCode_, &QPushButton::clicked, this, [this] {
            if (accessCode_.isEmpty() || attempt_) return;
            QGuiApplication::clipboard()->setText(
                tr("Osmium 设备ID: %1 | 远控代码: %2").arg(displayId(signal_.deviceId()), accessCode_));
            postStatus(tr("已复制设备 ID 和验证码。"));
        });
        connect(reconnectAction_, &QAction::triggered, this, [this] { signal_.retryNow(); });
        connect(allowInput_, &QCheckBox::toggled, this, [this](bool checked) {
            QSettings().setValue(QStringLiteral("ui/allowInput"), checked);
            refresh();
        });
        connect(verification_, &QComboBox::currentIndexChanged, this, [](int index) {
            QSettings().setValue(QStringLiteral("ui/localApproval"), index == 1);
        });
        connect(resolution_, &QComboBox::currentIndexChanged, this, [this] {
            QSettings().setValue(QStringLiteral("ui/resolution"), resolution_->currentData());
        });
        connect(frameRate_, &QComboBox::currentIndexChanged, this, [this] {
            QSettings().setValue(QStringLiteral("ui/frameRate"), frameRate_->currentData());
        });
        connect(qApp, &QGuiApplication::screenAdded, this, [this] { updateScreens(); });
        connect(qApp, &QGuiApplication::screenRemoved, this, [this] { updateScreens(); });
        connect(connectButton_, &QPushButton::clicked, this, [this] {
            if (attempt_) end(tr("连接已断开。"), true);
            else connectRemote();
        });
        connect(code_, &QLineEdit::returnPressed, this, [this] {
            if (connectButton_->isEnabled() && !attempt_) connectRemote();
        });
        connect(target_, &QLineEdit::returnPressed, this, [this] {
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
            postStatus(tr("等待连接。请将设备 ID 和访问码发给控制端。"));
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
        if (openAccount) showPage(Account);
        signal_.start();
    }

    ~OsmiumWindow() override
    {
        if (accountDialog_) delete accountDialog_.data();
        closeSharing();
        media_.reset();
        view_.reset();
        signal_.stop();
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (!quitting_ && desktop_.canHideToTray()) {
            event->ignore();
            QApplication::setQuitOnLastWindowClosed(false);
            hide();
            return;
        }
        DesktopShell::closeEvent(event);
    }

private:
    enum class Phase { Challenge, Proof, Approval, Bridge, Media, Closing };
    struct Attempt {
        QString id;
        QString peer;
        QString peerName;
        QByteArray accessCode;
        MediaSession::Token token{};
        MediaSession::Key tag{};
        std::unique_ptr<EcdhKeyPair> keys;
        QJsonArray candidates;
        Phase phase = Phase::Challenge;
        bool host = false;
        bool viewOnly = false;
        bool streaming = false;
        ~Attempt()
        {
            mbedtls_platform_zeroize(tag.data(), tag.size());
            mbedtls_platform_zeroize(accessCode.data(), accessCode.size());
        }
    };

    void refresh()
    {
        const bool online = signal_.registered();
        const bool authenticated = signal_.authenticated();
        const bool hostControlled = attempt_ && attempt_->host && attempt_->streaming;
        desktop_.setSharingStatus(sharingRequested_ && captureFd_ >= 0, hostControlled);
        setHomeStatus(signal_.deviceName(), online, hostControlled);
        setAccountName(signal_.accountName());
        networkStatus_->setText(online ? tr("信令已连接") : tr("正在连接信令服务…"));
        reconnectAction_->setEnabled(!attempt_ && !sharingRequested_);
        loginPrompt_->setVisible(!signal_.canControl());
        const bool accountReady = online && !sharingRequested_ && !attempt_ && !signal_.loggingIn() && !accountDialog_;
        loginButton_->setText(authenticated ? tr("退出登录") : tr("使用密钥登录"));
        loginButton_->setEnabled(accountReady);
        loginKey_->setEnabled(accountReady && !authenticated);
        for (auto* method : {qrLoginButton_, emailLoginButton_, oauthLoginButton_})
            method->setEnabled(accountReady && !authenticated);
        accountState_->setText(authenticated ? tr("已登录，可以发起远程控制。") :
            !online ? tr("正在连接信令服务…") : tr("登录 Osmium 账户后，即可发起远程控制。"));
        deviceLabel_->setText(displayId(signal_.deviceId()));
        refreshAccessCode();
        allowInput_->setEnabled(!sharingRequested_ && !attempt_);
        syncInputButton();
        verification_->setEnabled(!attempt_);
        screen_->setEnabled(useScreenSelector() && !sharingRequested_ && !attempt_);
        shareButton_->setEnabled(sharingRequested_ || (online && !attempt_));
        shareButton_->setChecked(sharingRequested_);
        shareButton_->setToolTip(sharingRequested_ ? tr("停止共享") : tr("允许他人远程协助"));
        const bool controller = attempt_ && !attempt_->host;
        target_->setEnabled(!sharingRequested_ && !attempt_);
        code_->setEnabled(target_->isEnabled());
        viewOnly_->setEnabled(target_->isEnabled());
        connectButton_->setEnabled((online && !sharingRequested_ && !attempt_) ||
            (controller && attempt_->phase != Phase::Closing));
        connectButton_->setText(controller ? tr("断开连接") : tr("连接"));
    }

    void reveal(bool account)
    {
        if (quitting_) return;
        if (account) showPage(Account);
        if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
        show();
        QApplication::setQuitOnLastWindowClosed(true);
        auto* active = QApplication::activeModalWidget();
        auto* target = active ? active : this;
        if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) target->raise();
        target->activateWindow();
    }

    void refreshAccessCode()
    {
        const bool available = !accessCode_.isEmpty() && !attempt_;
        if (!available) showCode_->setChecked(false);
        const bool visible = showCode_->isChecked();
        codeLabel_->setText(available ? visible ? accessCode_ : tr("••••••") : tr("—"));
        for (auto* button : {showCode_, refreshCode_, copyCode_}) button->setEnabled(available);
        const auto action = visible ? tr("隐藏验证码") : tr("显示验证码");
        showCode_->setAccessibleName(action);
        showCode_->setToolTip(action);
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
            postStatus({});
            return;
        }
        const auto key = loginKey_->text().trimmed();
        if (key.isEmpty()) {
            postStatus(tr("请输入登录密钥。"));
            loginKey_->setFocus();
            return;
        }
        loginKey_->clear();
        postStatus(tr("正在登录…"));
        signal_.loginWithKey(key);
    }

    template<typename Dialog>
    void openLogin()
    {
        if (accountDialog_ || !signal_.registered() || signal_.loggingIn() ||
            signal_.authenticated() || sharingRequested_ || attempt_) return;
        const auto device = signal_.deviceId();
        auto* dialog = new Dialog(signal_.accountApi(), signal_.accountIdentity(), this);
        accountDialog_ = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &Dialog::sessionReady, this, [this, device](const QJsonObject& data) {
            postStatus(tr("正在确认账户登录…"));
            signal_.adoptAccountSession(data, device);
        });
        connect(dialog, &QDialog::finished, this, [this] {
            accountDialog_.clear();
            refresh();
        });
        refresh();
        dialog->open();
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
        postStatus(position ? tr("请在 KDE 授权窗口确认共享。") : tr("请在系统授权窗口确认共享。"));
        refresh();
        portal_.begin(allowInput_->isChecked(), position);
    }

    void closeSharing()
    {
        if (!std::exchange(sharingRequested_, false)) return;
        signal_.setAllowRemote(false);
        accessCode_.clear();
        showCode_->setChecked(false);
        if (captureFd_ >= 0) ::close(std::exchange(captureFd_, -1));
        portal_.close();
    }

    void connectRemote()
    {
        if (!signal_.canControl()) {
            showPage(Account);
            qrLoginButton_->setFocus();
            return;
        }
        const auto peer = deviceNumber(target_->text());
        const auto code = code_->text().trimmed().toUpper().toUtf8();
        if (peer.isEmpty() || peer == signal_.deviceId() || code.isEmpty()) {
            postStatus(tr("请输入对方的设备 ID 和访问码。"));
            return;
        }
        auto next = std::make_unique<Attempt>();
        next->keys = std::make_unique<EcdhKeyPair>();
        if (!RandomBytes(next->token.data(), next->token.size()) || !GenerateEcdhP256KeyPair(*next->keys)) {
            postStatus(tr("无法生成会话密钥。"));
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
        postStatus(tr("正在联系被控端…"));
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
            attempt_->peerName = message["hostName"].toString().simplified().left(64);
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
            if (verification_->currentIndex() == 1) askToApprove();
            else approveIncoming();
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
        next->peerName = request["clientName"].toString().simplified().left(64);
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
        postStatus(tr("正在验证控制端的访问码…"));
        refresh();
    }

    void askToApprove()
    {
        attempt_->phase = Phase::Approval;
        const auto id = attempt_->id;
        const auto peer = attempt_->peerName.isEmpty() ? displayId(attempt_->peer) :
            tr("%1 (%2)").arg(attempt_->peerName, displayId(attempt_->peer));
        auto* dialog = new QMessageBox(QMessageBox::Question, tr("收到远程协助请求"), {},
                                      QMessageBox::Yes | QMessageBox::No, this);
        dialog->setTextFormat(Qt::PlainText);
        dialog->setText(tr("允许 %1 远程协助本机？").arg(peer));
        dialog->button(QMessageBox::Yes)->setText(tr("允许"));
        dialog->button(QMessageBox::No)->setText(tr("拒绝"));
        dialog->setDefaultButton(QMessageBox::No);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        approvalDialog_ = dialog;
        connect(dialog, &QDialog::finished, this, [this, id](int result) {
            approvalDialog_.clear();
            if (!attempt_ || attempt_->id != id || attempt_->phase != Phase::Approval) return;
            if (result == QMessageBox::Yes) {
                approveIncoming();
            } else {
                reject(id, attempt_->peer, "USER_DECLINED", "Host user declined connection");
                end(tr("已拒绝本次协助请求。"), false);
            }
        });
        timeout_.start(12000);
        dialog->open();
    }

    void approveIncoming()
    {
        publishCandidates("connect_auth_verified", {
            {"targetClientDeviceId", attempt_->peer}, {"hostVersion", protocolVersion},
        });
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
        postStatus(tr("正在建立局域网直连…"));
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
            view_->setPeerName(attempt_->peerName.isEmpty() ? displayId(attempt_->peer) : attempt_->peerName);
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
            attempt_->streaming = true;
            if (view_) {
                addRecentDevice(attempt_->peer, attempt_->peerName);
                view_->show();
            }
            postStatus(attempt_->host ? tr("正在共享桌面。") : tr("远程桌面已连接。"));
            refresh();
            confirm(id);
            QTimer::singleShot(2000, this, [this, id] { confirm(id); });
        }, Qt::QueuedConnection);
        connect(media_.get(), &MediaSession::finished, this, [this, id](const auto& error) {
            if (!attempt_ || attempt_->id != id) return;
            if (attempt_->phase != Phase::Closing) {
                notifyEnd(!error.isEmpty());
                postStatus(error.isEmpty() ? tr("远程会话已结束。") : error);
            }
            resetAttempt();
        }, Qt::QueuedConnection);
        const auto size = resolution_->currentData().toSize();
        const MediaSession::VideoProfile profile{size.width(), size.height(), frameRate_->currentData().toInt()};
        media_->start(attempt_->token, attempt_->tag, candidates, route["kcpEnabled"].toBool(),
            route["samePublicNetwork"].toBool(), route["punchDelayMs"].toInt(),
            attempt_->viewOnly, attempt_->host ? std::exchange(captureFd_, -1) : -1, nodeId_, view_.get(), profile);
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
        if (approvalDialog_) {
            disconnect(approvalDialog_, nullptr, this, nullptr);
            approvalDialog_->close();
            approvalDialog_.clear();
        }
        closeSharing();
        postStatus(message);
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

    DesktopIntegration& desktop_;
    Signaling signal_;
    PortalSession portal_;
    QTimer timeout_;
    QTimer bridgeRetry_;
    std::unique_ptr<Attempt> attempt_;
    std::unique_ptr<ControllerView> view_;
    std::unique_ptr<MediaSession> media_;
    QPointer<QMessageBox> approvalDialog_;
    QPointer<QDialog> accountDialog_;
    bool accountWasAuthenticated_ = false;
    QString accessCode_;
    uint32_t nodeId_ = 0;
    int captureFd_ = -1;
    bool sharingRequested_ = false;
    bool quitting_ = false;
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Osmium"));
    app.setApplicationVersion(QString::fromLatin1(protocolVersion));
    app.setDesktopFileName(QStringLiteral("io.github.OsmiumRemote.Osmium"));
    app.setWindowIcon(QIcon(QStringLiteral(":/osmium/logo.png")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Osmium 原生 Linux 远程桌面"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption server(QStringLiteral("server"), QObject::tr("Osmium TLS 信令服务器"), QStringLiteral("URL"),
                              QStringLiteral("wss://osmium.fufu.skin"));
    QCommandLineOption account(QStringLiteral("account"), QObject::tr("打开账户管理"));
    parser.addOption(server);
    parser.addOption(account);
    parser.process(app);
    const QUrl endpoint(parser.value(server));
    if (!endpoint.isValid() || endpoint.scheme() != "wss" || endpoint.host().isEmpty() ||
        !endpoint.userInfo().isEmpty() || endpoint.hasQuery() || endpoint.hasFragment()) {
        qCritical("Expected a wss:// Osmium signaling URL");
        return 2;
    }
    DesktopIntegration desktop(endpoint);
    const auto startup = desktop.start(parser.isSet(account), parser.isSet(server));
    if (startup != DesktopIntegration::Startup::Primary)
        return startup == DesktopIntegration::Startup::Forwarded ? 0 : 1;

    OsmiumWindow window(endpoint, desktop, parser.isSet(account));
    window.show();
    return app.exec();
}
