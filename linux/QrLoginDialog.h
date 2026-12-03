#pragma once

#include <QDeadlineTimer>
#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

class AccountApi;
class QLabel;
class QNetworkReply;
class QPushButton;

class QrLoginDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit QrLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent = nullptr);
    ~QrLoginDialog() override;

    void done(int result) override;

signals:
    void sessionReady(const QJsonObject& data);

private:
    class QrImage;
    enum class Step { Idle, Creating, Challenge, Scan };

    void start();
    void stop(bool cancelRemote);
    void finishWithStatus(const QString& status, bool cancelRemote = false);
    void updateCountdown();
    void poll();
    void handleReply(QNetworkReply* reply);
    void startChallenge(const QJsonObject& challenge);
    void startScan(const QJsonObject& data);
    void updateScan(const QJsonObject& data);
    void openVerification();

    QPointer<AccountApi> api_;
    const QJsonObject identity_;
    QPointer<QNetworkReply> request_;
    QTimer pollTimer_;
    QTimer countdownTimer_;
    QDeadlineTimer deadline_;
    Step step_ = Step::Idle;
    bool closing_ = false;
    QString qrId_;
    QUrl pollUrl_;
    QByteArray pollSecret_;
    int pollIntervalMs_ = 1500;
    QUrl verificationUrl_;

    QrImage* image_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* countdown_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QPushButton* verify_ = nullptr;
};
