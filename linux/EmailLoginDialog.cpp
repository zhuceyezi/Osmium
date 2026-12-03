#include "EmailLoginDialog.h"

#include "AccountApi.h"

#include <algorithm>
#include <limits>

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkReply>
#include <QPushButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
constexpr int captchaRequired = 100;
constexpr int challengePending = 101;
constexpr int twoFactorRequired = 102;
constexpr int twoFactorExpired = 3020;
constexpr int pollIntervalMs = 1200;
}

EmailLoginDialog::EmailLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent)
    : QDialog(parent), api_(api), identity_(identity)
{
    setWindowTitle(tr("邮箱登录"));

    fields_ = new QStackedWidget(this);
    fields_->setMinimumWidth(370);
    auto* credentials = new QWidget(fields_);
    auto* credentialsForm = new QFormLayout(credentials);
    credentialsForm->setContentsMargins(0, 0, 0, 0);
    email_ = new QLineEdit(credentials);
    email_->setInputMethodHints(Qt::ImhEmailCharactersOnly | Qt::ImhNoPredictiveText);
    password_ = new QLineEdit(credentials);
    password_->setEchoMode(QLineEdit::Password);
    password_->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    credentialsForm->addRow(tr("邮箱"), email_);
    credentialsForm->addRow(tr("密码"), password_);
    fields_->addWidget(credentials);

    auto* twoFactor = new QWidget(fields_);
    auto* twoFactorForm = new QFormLayout(twoFactor);
    twoFactorForm->setContentsMargins(0, 0, 0, 0);
    code_ = new QLineEdit(twoFactor);
    code_->setInputMethodHints(Qt::ImhDigitsOnly | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    twoFactorForm->addRow(tr("动态验证码"), code_);
    fields_->addWidget(twoFactor);
    fields_->addWidget(new QWidget(fields_));

    status_ = new QLabel(this);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    status_->setFixedHeight(status_->fontMetrics().lineSpacing() * 4);

    auto* buttons = new QDialogButtonBox(this);
    auto* cancel = buttons->addButton(tr("取消"), QDialogButtonBox::RejectRole);
    action_ = buttons->addButton(tr("打开浏览器"), QDialogButtonBox::AcceptRole);
    action_->setDefault(true);
    action_->setFixedWidth(action_->sizeHint().width());
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->addWidget(fields_);
    layout->addWidget(status_);
    layout->addWidget(buttons);

    connect(action_, &QPushButton::clicked, this, &EmailLoginDialog::submit);
    connect(cancel, &QPushButton::clicked, this, &EmailLoginDialog::reject);
    pollTimer_.setSingleShot(true);
    expiryTimer_.setSingleShot(true);
    expiryTimer_.setTimerType(Qt::PreciseTimer);
    connect(&pollTimer_, &QTimer::timeout, this, &EmailLoginDialog::pollChallenge);
    connect(&expiryTimer_, &QTimer::timeout, this, [this] {
        cancelReply();
        endChallenge(tr("安全验证已过期，请重试。"));
    });
    setStep(Step::Credentials);
}

EmailLoginDialog::~EmailLoginDialog()
{
    cancelReply();
}

void EmailLoginDialog::done(int result)
{
    cancelReply();
    clearChallenge();
    password_->clear();
    code_->clear();
    twoFaToken_.clear();
    QDialog::done(result);
}

void EmailLoginDialog::setStep(Step step)
{
    step_ = step;
    fields_->setCurrentIndex(static_cast<int>(step));
    status_->clear();
    switch (step) {
    case Step::Credentials:
        action_->setText(tr("登录"));
        (email_->text().isEmpty() ? email_ : password_)->setFocus();
        break;
    case Step::TwoFactor:
        action_->setText(tr("验证"));
        status_->setText(tr("请输入身份验证器生成的 6 位动态验证码。"));
        code_->setFocus();
        break;
    case Step::Challenge:
        action_->setText(tr("打开浏览器"));
        status_->setText(tr("账号服务要求进行安全验证。请在浏览器中完成，然后回到此窗口。"));
        action_->setFocus();
        break;
    }
}

void EmailLoginDialog::submit()
{
    if (completed_) return;
    if (step_ == Step::Challenge) {
        openChallenge();
        return;
    }
    if (reply_) return;

    if (step_ == Step::TwoFactor) {
        static const QRegularExpression sixDigits(QStringLiteral("^[0-9]{6}$"));
        const auto code = code_->text().trimmed();
        if (!sixDigits.match(code).hasMatch()) {
            status_->setText(tr("请输入 6 位动态验证码。"));
            code_->setFocus();
            return;
        }
        const QJsonObject payload{{"two_fa_token", twoFaToken_}, {"code", code}};
        code_->clear();
        status_->setText(tr("正在验证…"));
        watchReply(api_.post(api_.sameOrigin(QStringLiteral("/api/auth/login/2fa/verify")), payload));
        return;
    }

    const auto email = email_->text().trimmed();
    const auto at = email.indexOf('@');
    if (at < 1 || at == email.size() - 1) {
        status_->setText(tr("请输入有效的电子邮箱地址。"));
        email_->setFocus();
        return;
    }
    const auto length = password_->text().size();
    if (length < 8 || length > 128) {
        status_->setText(tr("密码长度应为 8 至 128 个字符。"));
        password_->setFocus();
        return;
    }
    if (identity_.value("device_id").toString().isEmpty() || identity_.value("device_secret").toString().isEmpty()) {
        status_->setText(tr("设备身份尚未准备好，请稍后重试。"));
        return;
    }

    const QJsonObject payload{
        {"email", email}, {"password", password_->text()},
        {"device_id", identity_.value("device_id")}, {"device_name", identity_.value("device_name")},
        {"device_secret", identity_.value("device_secret")}, {"os_version", identity_.value("os_version")},
    };
    password_->clear();
    status_->setText(tr("正在登录…"));
    watchReply(api_.post(api_.sameOrigin(QStringLiteral("/api/auth/login")), payload));
}

void EmailLoginDialog::watchReply(QNetworkReply* reply)
{
    if (!reply) {
        const auto message = tr("无法连接账号服务，请检查服务器地址后重试。");
        if (step_ == Step::Challenge) endChallenge(message);
        else status_->setText(message);
        return;
    }
    reply_ = reply;
    if (step_ != Step::Challenge) {
        fields_->setEnabled(false);
        action_->setEnabled(false);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply_ = nullptr;
        fields_->setEnabled(true);
        action_->setEnabled(true);
        reply->deleteLater();
        handleReply(reply);
    });
}

void EmailLoginDialog::handleReply(QNetworkReply* reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto networkError = reply->error();
    const auto body = reply->isOpen() ? reply->read(AccountApi::maxResponseBytes + 1) : QByteArray{};
    const bool polling = step_ == Step::Challenge;
    const bool successfulStatus = status >= 200 && status < 300 && networkError == QNetworkReply::NoError;
    const bool clientError = status >= 400 && status < 500;
    QJsonObject envelope;
    if ((successfulStatus || clientError) && body.size() <= AccountApi::maxResponseBytes) {
        envelope = QJsonDocument::fromJson(body).object();
    }
    const auto data = envelope.value("data").toObject();
    const int code = envelope.value("code").toInt(-1);

    if (polling && successfulStatus && (code == challengePending ||
            envelope.value("status").toString().compare(QStringLiteral("pending"), Qt::CaseInsensitive) == 0)) {
        status_->setText(tr("正在等待安全验证。请在浏览器中完成验证。"));
        pollTimer_.start(pollIntervalMs);
        return;
    }
    if (polling && status == 0 && networkError != QNetworkReply::SslHandshakeFailedError &&
            networkError != QNetworkReply::OperationCanceledError) {
        status_->setText(tr("暂时无法获取验证结果，正在重试…"));
        pollTimer_.start(2500);
        return;
    }
    if (successfulStatus && status == 202 && code == captchaRequired) {
        auto challenge = envelope.value("challenge").toObject();
        if (challenge.isEmpty()) challenge = data;
        beginChallenge(challenge);
        return;
    }

    const bool ok = successfulStatus && envelope.value("ok").toBool();
    if (code == twoFactorRequired || (polling && ok && data.contains("two_fa_token"))) {
        const auto token = data.value("two_fa_token").toString().trimmed();
        if (!token.isEmpty()) {
            clearChallenge();
            twoFaToken_ = token;
            setStep(Step::TwoFactor);
            return;
        }
    } else if (ok && code != challengePending &&
               !data.value("stoken").toString().trimmed().isEmpty() &&
               !data.value("ltoken").toString().trimmed().isEmpty()) {
        completed_ = true;
        clearChallenge();
        const QPointer<EmailLoginDialog> dialog(this);
        emit sessionReady(data);
        if (dialog) accept();
        return;
    }

    if (code == twoFactorExpired || (status == 410 && step_ == Step::TwoFactor)) {
        clearChallenge();
        twoFaToken_.clear();
        setStep(Step::Credentials);
        status_->setText(tr("两步验证已过期，请重新登录。"));
        return;
    }
    const auto message = failureMessage(code, status);
    if (polling) endChallenge(message);
    else {
        status_->setText(message);
        (step_ == Step::TwoFactor ? code_ : password_)->setFocus();
    }
}

void EmailLoginDialog::cancelReply()
{
    if (!reply_) return;
    auto* reply = reply_.data();
    reply_ = nullptr;
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
}

void EmailLoginDialog::beginChallenge(const QJsonObject& challenge)
{
    const auto captchaUrl = api_.sameOrigin(challenge.value("captcha_url").toString());
    auto pollAddress = challenge.value("poll_url").toString();
    const auto challengeId = challenge.value("challenge_id").toString();
    static const QRegularExpression validId(QStringLiteral("^[a-zA-Z0-9_-]{1,256}\\z"));
    if (pollAddress.isEmpty() && validId.match(challengeId).hasMatch()) {
        pollAddress = QStringLiteral("/api/challenge/") + challengeId;
    }
    const auto pollUrl = api_.sameOrigin(pollAddress);
    const auto secret = challenge.value("challenge_secret").toString().toUtf8();
    if (captchaUrl.scheme() != QStringLiteral("https") || pollUrl.scheme() != QStringLiteral("https") ||
            secret.isEmpty() || !std::all_of(secret.cbegin(), secret.cend(), [](char c) { return c >= 33 && c <= 126; })) {
        endChallenge(tr("账号服务未提供有效的浏览器验证，请重试或使用官方客户端登录。"));
        return;
    }

    clearChallenge();
    captchaUrl_ = captchaUrl;
    pollUrl_ = pollUrl;
    challengeSecret_ = secret;
    const int expiresIn = challenge.value("expires_in").toInt(300);
    expiryTimer_.start(std::min(expiresIn > 0 ? expiresIn : 300, std::numeric_limits<int>::max() / 1000) * 1000);
    setStep(Step::Challenge);
}

void EmailLoginDialog::openChallenge()
{
    if (QDesktopServices::openUrl(captchaUrl_)) {
        status_->setText(tr("正在等待安全验证。请在浏览器中完成验证。"));
        if (!reply_ && !pollTimer_.isActive()) pollTimer_.start(pollIntervalMs);
    } else {
        status_->setText(tr("无法打开默认浏览器，请检查浏览器设置后重试。"));
    }
}

void EmailLoginDialog::pollChallenge()
{
    if (step_ == Step::Challenge && !reply_) {
        watchReply(api_.get(pollUrl_, "X-Challenge-Secret", challengeSecret_));
    }
}

void EmailLoginDialog::endChallenge(const QString& message)
{
    clearChallenge();
    setStep(twoFaToken_.isEmpty() ? Step::Credentials : Step::TwoFactor);
    status_->setText(message);
}

void EmailLoginDialog::clearChallenge()
{
    pollTimer_.stop();
    expiryTimer_.stop();
    captchaUrl_.clear();
    pollUrl_.clear();
    challengeSecret_.clear();
}

QString EmailLoginDialog::failureMessage(int code, int status) const
{
    switch (code) {
    case 1004: return tr("请输入有效的电子邮箱地址。");
    case 1005: return tr("密码长度应为 8 至 128 个字符。");
    case 2002:
    case 2004: return tr("邮箱或密码错误，请重试。");
    case 2005: return tr("账号已锁定，请先解锁。");
    case 3001:
    case 3002: return tr("安全验证已过期，请重试。");
    case 1006:
    case 3019: return tr("动态验证码有误，请重试。");
    case 4001: return tr("请求过于频繁，请稍后重试。");
    case 4023: return tr("当前客户端版本已停用，请更新后重试。");
    case 4024: return tr("设备 ID 发生冲突，请重试。");
    }
    if (status == 0) return tr("无法连接账号服务，请检查网络后重试。");
    if (status == 423) return tr("账号已锁定，请先解锁。");
    if (status == 426) return tr("当前客户端版本已停用，请更新后重试。");
    if (status == 429) return tr("请求过于频繁，请稍后重试。");
    if (status >= 500) return tr("账号服务暂时不可用，请稍后重试。");
    if (step_ == Step::Challenge) return tr("安全验证未完成，请重试。");
    return tr("登录失败，请重试。");
}
