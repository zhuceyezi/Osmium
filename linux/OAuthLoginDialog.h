#pragma once

#include <array>
#include <functional>

#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

class AccountApi;
class QLabel;
class QLineEdit;
class QNetworkReply;
class QPushButton;

class OAuthLoginDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit OAuthLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent = nullptr);
    ~OAuthLoginDialog() override;

signals:
    void sessionReady(const QJsonObject& data);

protected:
    void done(int result) override;

private:
    enum class Phase { Loading, Ready, Starting, Authorizing, TwoFactor, Verifying, Closed };

    void loadProviders();
    void start(const QString& provider);
    void authorizationStarted(const QString& provider, const QJsonObject& data);
    void openBrowser();
    void poll();
    void verifyCode();
    void watchReply(QNetworkReply* reply, std::function<void(QNetworkReply*)> handler);
    void showPhase(Phase phase, const QString& message);
    void fail(const QString& message);
    void clearAuthorization(bool cancel);
    void complete(const QJsonObject& session);
    void shutdown();

    QPointer<AccountApi> api_;
    QJsonObject identity_;
    Phase phase_ = Phase::Loading;
    bool providersLoaded_ = false;
    std::array<bool, 3> available_{};
    std::array<QPushButton*, 3> providerButtons_{};
    QLabel* status_ = nullptr;
    QWidget* verification_ = nullptr;
    QLineEdit* code_ = nullptr;
    QPushButton* verify_ = nullptr;
    QPushButton* retry_ = nullptr;
    QPushButton* reopen_ = nullptr;

    QPointer<QNetworkReply> reply_;
    QTimer pollTimer_;
    QTimer expiryTimer_;
    QUrl pollUrl_;
    QUrl authorizeUrl_;
    QString provider_;
    QString state_;
    QByteArray pollSecret_;
    QString twoFaToken_;
    int pollInterval_ = 1200;
    int pollErrors_ = 0;
};
