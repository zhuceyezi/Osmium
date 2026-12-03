#include "Signaling.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUuid>

namespace {
constexpr auto protocolVersion = "1.3.0.0";

QString identityPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/device.json";
}

QString newSecret()
{
    QByteArray bytes(32, Qt::Uninitialized);
    auto* random = QRandomGenerator::system();
    for (char& byte : bytes) byte = static_cast<char>(random->bounded(256));
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool validId(const QString& value)
{
    static const QRegularExpression digits(QStringLiteral("^[0-9]{6,12}$"));
    return digits.match(value).hasMatch();
}
}

Signaling::Signaling(const QUrl& endpoint, QObject* parent)
    : QObject(parent), endpoint_(endpoint), accountApi_(endpoint),
      instanceId_(QUuid::createUuid().toString(QUuid::WithoutBraces)),
      deviceName_(QSysInfo::machineHostName().left(64))
{
    if (deviceName_.isEmpty()) deviceName_ = QStringLiteral("Osmium Linux");
    QFile file(identityPath());
    if (file.open(QIODevice::ReadOnly)) {
        const auto identity = QJsonDocument::fromJson(file.read(4096)).object();
        deviceId_ = identity["deviceId"].toString();
        deviceSecret_ = identity["deviceSecret"].toString();
    }
    if (!validId(deviceId_) || deviceSecret_.size() < 16) {
        auto* random = QRandomGenerator::system();
        deviceId_ = QString::number(random->bounded(100000000, 1000000000));
        deviceSecret_ = newSecret();
        if (!saveIdentity()) qWarning("Osmium could not save the local device identity");
    }

    socket_.setMaxAllowedIncomingFrameSize(65536);
    socket_.setMaxAllowedIncomingMessageSize(65536);
    reconnect_.setSingleShot(true);
    reconnect_.setInterval(3000);
    heartbeat_.setInterval(5000);
    loginConfirmation_.setSingleShot(true);
    loginConfirmation_.setInterval(12000);
    connect(&loginConfirmation_, &QTimer::timeout, this, [this] {
        logout();
        emit loginFailed(tr("信令服务未确认登录，请重试。"));
    });
    connect(&socket_, &QWebSocket::connected, this, &Signaling::registerDevice);
    connect(&socket_, &QWebSocket::textMessageReceived, this, &Signaling::receive);
    connect(&socket_, &QWebSocket::disconnected, this, [this] {
        registered_ = guestController_ = authenticated_ = false;
        heartbeat_.stop();
        if (running_) reconnect_.start();
        emit statusChanged();
    });
    connect(&socket_, &QWebSocket::errorOccurred, this, [this] {
        if (running_ && socket_.state() == QAbstractSocket::UnconnectedState) reconnect_.start();
    });
    connect(&reconnect_, &QTimer::timeout, this, &Signaling::open);
    connect(&heartbeat_, &QTimer::timeout, this, [this] {
        if (!registered_ || lastActivity_.elapsed() >= 20000) {
            socket_.abort();
            return;
        }
        send({{"type", "ping"}, {"clientTs", QDateTime::currentMSecsSinceEpoch()}});
    });
}

void Signaling::start()
{
    if (running_) return;
    running_ = true;
    open();
}

void Signaling::stop()
{
    running_ = false;
    reconnect_.stop();
    heartbeat_.stop();
    loginConfirmation_.stop();
    socket_.close();
}

void Signaling::retryNow()
{
    if (!running_) return;
    socket_.abort();
    reconnect_.stop();
    open();
}

void Signaling::open()
{
    if (socket_.state() == QAbstractSocket::UnconnectedState) {
        socket_.open(endpoint_);
        QTimer::singleShot(8000, &socket_, [this] {
            if (socket_.state() == QAbstractSocket::ConnectingState) socket_.abort();
        });
    }
}

bool Signaling::saveIdentity() const
{
    const auto path = identityPath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return false;
    const auto bytes = QJsonDocument(QJsonObject{
        {"deviceId", deviceId_}, {"deviceSecret", deviceSecret_},
    }).toJson(QJsonDocument::Compact);
    return file.write(bytes) == bytes.size() && file.commit();
}

void Signaling::registerDevice()
{
    fallbackSecret_ = newSecret();
    lastActivity_.start();
    heartbeat_.start();
    send({
        {"type", "register"}, {"deviceId", deviceId_}, {"deviceSecret", deviceSecret_},
        {"fallbackDeviceSecret", fallbackSecret_}, {"supportsDeviceIdReassign", true},
        {"instanceId", instanceId_}, {"deviceName", deviceName_}, {"allowRemote", allowRemote_},
        {"allowQuickLaunch", false}, {"clientVersion", protocolVersion},
        {"osVersion", "Linux " + QSysInfo::kernelVersion()}, {"ltoken", token_},
    });
}

void Signaling::send(const QJsonObject& message)
{
    if (socket_.state() != QAbstractSocket::ConnectedState) return;
    auto payload = message;
    if (message["type"] == "connect_request") payload["ltoken"] = token_;
    socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
}

void Signaling::receive(const QString& text)
{
    const auto message = QJsonDocument::fromJson(text.toUtf8()).object();
    if (message.isEmpty()) return;
    lastActivity_.restart();
    const auto type = message["type"].toString();
    if (type == "registered") {
        const auto assigned = message["deviceId"].toString();
        if (validId(assigned) && (assigned != deviceId_ || message["deviceIdReassigned"].toBool())) {
            deviceId_ = assigned;
            if (message["useFallbackSecret"].toBool()) deviceSecret_ = fallbackSecret_;
            if (!saveIdentity()) qWarning("Osmium could not save the reassigned device identity");
        }
        registered_ = true;
        guestController_ = message["guestControllerEnabled"].toBool();
        authenticated_ = message["accountAuthenticated"].toBool();
        finishAccountAuthentication();
        publishStatus();
        emit statusChanged();
        return;
    }
    if (type == "service_policy") {
        guestController_ = message["guestControllerEnabled"].toBool(guestController_);
        emit statusChanged();
        return;
    }
    if (type == "auth_updated") {
        authenticated_ = message["accountAuthenticated"].toBool();
        finishAccountAuthentication();
        emit statusChanged();
        return;
    }
    if (type != "pong") emit messageReceived(message);
}

void Signaling::setAllowRemote(bool allow)
{
    allowRemote_ = allow;
    publishStatus();
}

void Signaling::publishStatus()
{
    if (registered_) send({
        {"type", "update_status"}, {"allowRemote", allowRemote_}, {"allowQuickLaunch", false},
        {"deviceName", deviceName_},
    });
}

QJsonObject Signaling::accountIdentity() const
{
    return {{"device_id", deviceId_}, {"device_secret", deviceSecret_}, {"device_name", deviceName_},
            {"os_version", "Linux " + QSysInfo::kernelVersion()}};
}

void Signaling::loginWithKey(const QString& key)
{
    if (!registered_ || loggingIn() || key.isEmpty()) return;
    const auto identity = deviceId_;
    auto payload = accountIdentity();
    payload["login_key"] = key;
    auto* reply = accountApi_.post(accountApi_.sameOrigin("/api/auth/login/key"), payload);
    if (!reply) return;
    loggingIn_ = true;
    emit statusChanged();
    connect(reply, &QNetworkReply::finished, this, [this, reply, identity] {
        const auto result = QJsonDocument::fromJson(reply->read(AccountApi::maxResponseBytes)).object();
        const auto data = result["data"].toObject();
        const auto success = reply->error() == QNetworkReply::NoError && !data["ltoken"].toString().isEmpty();
        reply->deleteLater();
        loggingIn_ = false;
        if (success) {
            adoptAccountSession(data, identity);
        } else {
            const auto detail = result["message"].toString().left(300);
            emit loginFailed(detail.isEmpty() ? tr("登录失败，请检查登录密钥后重试。") : detail);
            emit statusChanged();
        }
    });
}

void Signaling::adoptAccountSession(const QJsonObject& data, const QString& requestDeviceId)
{
    const auto token = data["ltoken"].toString();
    if (requestDeviceId != deviceId_ || token.isEmpty() || token.size() > 8192) {
        emit loginFailed(tr("登录会话已失效，请重新登录。"));
        emit statusChanged();
        return;
    }

    const auto assigned = data["device_id"].toString();
    const bool deviceChanged = validId(assigned) && assigned != deviceId_;
    if (deviceChanged) {
        deviceId_ = assigned;
        if (!saveIdentity()) qWarning("Osmium could not save the reassigned device identity");
    }
    token_ = token;
    accountName_ = data["username"].toString().simplified().left(64);
    awaitingLogin_ = true;
    loginConfirmation_.start();
    if (deviceChanged || !registered_) {
        retryNow();
    } else {
        send({{"type", "auth_update"}, {"ltoken", token_}});
    }
    emit statusChanged();
}

void Signaling::finishAccountAuthentication()
{
    if (!awaitingLogin_) return;
    awaitingLogin_ = false;
    loginConfirmation_.stop();
    if (!authenticated_) {
        token_.clear();
        accountName_.clear();
        emit loginFailed(tr("信令服务未接受登录，请重试。"));
    }
}

void Signaling::logout()
{
    token_.clear();
    accountName_.clear();
    authenticated_ = awaitingLogin_ = false;
    loginConfirmation_.stop();
    send({{"type", "auth_update"}, {"ltoken", ""}});
    emit statusChanged();
}
