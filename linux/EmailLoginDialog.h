#pragma once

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
class QStackedWidget;

class EmailLoginDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit EmailLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent = nullptr);
    ~EmailLoginDialog() override;
    void done(int result) override;

signals:
    void sessionReady(const QJsonObject& data);

private:
    enum class Step { Credentials, TwoFactor, Challenge };

    void setStep(Step step);
    void submit();
    void watchReply(QNetworkReply* reply);
    void handleReply(QNetworkReply* reply);
    void cancelReply();
    void beginChallenge(const QJsonObject& challenge);
    void openChallenge();
    void pollChallenge();
    void endChallenge(const QString& message);
    void clearChallenge();
    QString failureMessage(int code, int status) const;

    AccountApi& api_;
    const QJsonObject identity_;
    QStackedWidget* fields_ = nullptr;
    QLabel* status_ = nullptr;
    QLineEdit* email_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* code_ = nullptr;
    QPushButton* action_ = nullptr;
    Step step_ = Step::Credentials;
    bool completed_ = false;
    QPointer<QNetworkReply> reply_;
    QString twoFaToken_;
    QUrl captchaUrl_;
    QUrl pollUrl_;
    QByteArray challengeSecret_;
    QTimer pollTimer_;
    QTimer expiryTimer_;
};
