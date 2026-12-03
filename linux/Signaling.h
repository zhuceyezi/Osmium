#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>

#include "AccountApi.h"

class Signaling : public QObject
{
    Q_OBJECT

public:
    explicit Signaling(const QUrl& endpoint, QObject* parent = nullptr);
    void start();
    void stop();
    void retryNow();
    void setAllowRemote(bool allow);
    void loginWithKey(const QString& key);
    void adoptAccountSession(const QJsonObject& data, const QString& requestDeviceId);
    void logout();
    void send(const QJsonObject& message);
    bool registered() const { return registered_; }
    bool canControl() const { return guestController_ || authenticated_; }
    bool authenticated() const { return authenticated_; }
    bool loggingIn() const { return loggingIn_ || awaitingLogin_; }
    AccountApi& accountApi() { return accountApi_; }
    QJsonObject accountIdentity() const;
    QString deviceId() const { return deviceId_; }
    QString deviceName() const { return deviceName_; }
    QString accountName() const { return authenticated_ ? accountName_ : QString(); }

signals:
    void statusChanged();
    void messageReceived(const QJsonObject& message);
    void loginFailed(const QString& message);

private:
    void open();
    void registerDevice();
    void receive(const QString& message);
    bool saveIdentity() const;
    void publishStatus();
    void finishAccountAuthentication();

    QUrl endpoint_;
    QWebSocket socket_;
    AccountApi accountApi_;
    QTimer heartbeat_;
    QTimer reconnect_;
    QTimer loginConfirmation_;
    QElapsedTimer lastActivity_;
    QString deviceId_;
    QString deviceSecret_;
    QString fallbackSecret_;
    QString instanceId_;
    QString deviceName_;
    QString token_;
    QString accountName_;
    bool running_ = false;
    bool registered_ = false;
    bool guestController_ = false;
    bool allowRemote_ = false;
    bool authenticated_ = false;
    bool loggingIn_ = false;
    bool awaitingLogin_ = false;
};
