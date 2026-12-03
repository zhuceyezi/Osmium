#include "OAuthLoginDialog.h"

#include <algorithm>
#include <utility>

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkReply>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSysInfo>
#include <QVBoxLayout>

#include "AccountApi.h"

namespace {
constexpr std::array providerIds{"google", "qq", "wechat"};
// The service accepts the Windows desktop OAuth protocol, including for Linux identities.
const auto oauthPlatform = QStringLiteral("windows");
const auto providerEndpoint = QStringLiteral("/api/auth/oauth/providers?platform=") + oauthPlatform;
const auto startEndpoint = QStringLiteral("/api/auth/oauth/start");
const auto cancelEndpoint = QStringLiteral("/api/auth/oauth/cancel");
const auto verifyEndpoint = QStringLiteral("/api/auth/login/2fa/verify");
const auto secretHeader = QByteArrayLiteral("X-OAuth-Secret");

struct Response
{
    explicit Response(QNetworkReply* reply)
        : status(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()),
          transportError(reply->error() != QNetworkReply::NoError),
          retryAfter(reply->rawHeader("Retry-After").toInt())
    {
        const auto bytes = reply->read(AccountApi::maxResponseBytes + 1);
        if (bytes.size() > AccountApi::maxResponseBytes) return;
        const auto json = QJsonDocument::fromJson(bytes).object();
        code = json["code"].toInt();
        data = json["data"].toObject();
        ok = !transportError && status >= 200 && status < 300 && json["ok"].toBool();
    }

    int status;
    bool transportError;
    int retryAfter;
    int code = 0;
    QJsonObject data;
    bool ok = false;
};

QByteArray pollSecret(const QJsonObject& data)
{
    const auto value = data["poll_secret"].toString();
    static const QRegularExpression safeHeader(QStringLiteral("\\A[!-~]{1,1024}\\z"));
    return safeHeader.match(value).hasMatch() ? value.toLatin1() : QByteArray{};
}

void cancelAuthorization(AccountApi& api, const QString& state, const QByteArray& secret)
{
    if (state.isEmpty() || secret.isEmpty()) return;
    auto* reply = api.post(api.sameOrigin(cancelEndpoint), {{"state", state}}, secretHeader, secret);
    if (reply) QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

QUrl browserUrl(const AccountApi& api, const QString& provider, const QString& value)
{
    const QUrl url(value, QUrl::StrictMode);
    if (value.size() > 8192 || !url.isValid() || url.scheme() != QStringLiteral("https") ||
        url.host().isEmpty() || url.authority().contains('@') || url.hasFragment()) return {};

    const auto path = url.path(QUrl::FullyEncoded);
    if (!api.sameOrigin(value).isEmpty() && path == QStringLiteral("/api/auth/oauth/launch")) return url;
    if (url.port(443) != 443) return {};
    if (provider == QStringLiteral("google") && url.host() == QStringLiteral("accounts.google.com") &&
        (path == QStringLiteral("/o/oauth2/v2/auth") || path == QStringLiteral("/o/oauth2/auth"))) return url;
    if (provider == QStringLiteral("qq") && url.host() == QStringLiteral("graph.qq.com") &&
        path == QStringLiteral("/oauth2.0/authorize")) return url;
    if (provider == QStringLiteral("wechat") && url.host() == QStringLiteral("open.weixin.qq.com") &&
        path == QStringLiteral("/connect/qrconnect")) return url;
    return {};
}

bool validSession(const QJsonObject& session)
{
    return !session["stoken"].toString().isEmpty() && !session["ltoken"].toString().isEmpty();
}
}

OAuthLoginDialog::OAuthLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent)
    : QDialog(parent), api_(&api), identity_(identity)
{
    setWindowTitle(tr("第三方账号登录"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(12);

    auto* providers = new QHBoxLayout;
    const std::array labels{tr("Google 登录"), tr("QQ 登录"), tr("微信登录")};
    for (std::size_t index = 0; index < providerIds.size(); ++index) {
        auto* button = new QPushButton(labels[index]);
        button->setAutoDefault(false);
        providerButtons_[index] = button;
        providers->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [this, index] {
            if (available_[index]) start(QString::fromLatin1(providerIds[index]));
        });
    }
    layout->addLayout(providers);

    status_ = new QLabel;
    status_->setTextFormat(Qt::PlainText);
    status_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    status_->setWordWrap(true);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    status_->setFixedHeight(status_->fontMetrics().lineSpacing() * 3);
    layout->addWidget(status_);

    verification_ = new QWidget;
    auto policy = verification_->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    verification_->setSizePolicy(policy);
    auto* verificationRow = new QHBoxLayout(verification_);
    verificationRow->setContentsMargins(0, 0, 0, 0);
    code_ = new QLineEdit;
    code_->setMaxLength(6);
    code_->setEchoMode(QLineEdit::Password);
    code_->setPlaceholderText(tr("6 位动态验证码"));
    code_->setAccessibleName(tr("双重验证动态验证码"));
    code_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{6}")), code_));
    verify_ = new QPushButton(tr("验证"));
    verify_->setAutoDefault(false);
    verificationRow->addWidget(code_, 1);
    verificationRow->addWidget(verify_);
    layout->addWidget(verification_);

    auto* buttons = new QHBoxLayout;
    retry_ = new QPushButton(tr("重试加载"));
    auto retryPolicy = retry_->sizePolicy();
    retryPolicy.setRetainSizeWhenHidden(true);
    retry_->setSizePolicy(retryPolicy);
    reopen_ = new QPushButton(tr("重新打开浏览器"));
    auto* close = new QPushButton(tr("取消"));
    close->setAutoDefault(false);
    retry_->setAutoDefault(false);
    reopen_->setAutoDefault(false);
    buttons->addWidget(retry_);
    buttons->addStretch();
    buttons->addWidget(reopen_);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(retry_, &QPushButton::clicked, this, &OAuthLoginDialog::loadProviders);
    connect(reopen_, &QPushButton::clicked, this, &OAuthLoginDialog::openBrowser);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(verify_, &QPushButton::clicked, this, &OAuthLoginDialog::verifyCode);
    connect(code_, &QLineEdit::returnPressed, this, &OAuthLoginDialog::verifyCode);
    pollTimer_.setSingleShot(true);
    expiryTimer_.setSingleShot(true);
    connect(&pollTimer_, &QTimer::timeout, this, &OAuthLoginDialog::poll);
    connect(&expiryTimer_, &QTimer::timeout, this, [this] { fail(tr("授权已过期，请重新选择登录方式。")); });

    loadProviders();
    setFixedSize(sizeHint().expandedTo(QSize(420, 0)));
}

OAuthLoginDialog::~OAuthLoginDialog()
{
    shutdown();
}

void OAuthLoginDialog::done(int result)
{
    shutdown();
    QDialog::done(result);
}

void OAuthLoginDialog::watchReply(QNetworkReply* reply, std::function<void(QNetworkReply*)> handler)
{
    reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, handler = std::move(handler)] {
        reply_ = nullptr;
        reply->deleteLater();
        handler(reply);
    });
}

void OAuthLoginDialog::showPhase(Phase phase, const QString& message)
{
    phase_ = phase;
    status_->setText(message);
    for (std::size_t index = 0; index < providerButtons_.size(); ++index) {
        providerButtons_[index]->setEnabled(phase == Phase::Ready && available_[index]);
        providerButtons_[index]->setToolTip(providersLoaded_ && !available_[index] ?
                                          tr("账号服务暂未开放此登录方式。") : QString{});
    }
    retry_->setVisible(!providersLoaded_);
    retry_->setEnabled(phase == Phase::Ready && !providersLoaded_);
    reopen_->setEnabled(phase == Phase::Authorizing);
    verification_->setVisible(phase == Phase::TwoFactor || phase == Phase::Verifying);
    verification_->setEnabled(phase == Phase::TwoFactor);
}

void OAuthLoginDialog::loadProviders()
{
    if (phase_ == Phase::Closed || !api_) return;
    showPhase(Phase::Loading, tr("正在查询可用的登录方式…"));
    auto* reply = api_->get(api_->sameOrigin(providerEndpoint));
    if (!reply) {
        showPhase(Phase::Ready, tr("账号服务地址无效。"));
        return;
    }
    watchReply(reply, [this](QNetworkReply* finished) {
        const Response response(finished);
        if (!response.ok || response.data.isEmpty()) {
            showPhase(Phase::Ready, tr("无法加载登录方式，请检查网络后重试。"));
            return;
        }
        providersLoaded_ = true;
        const auto advertised = response.data["providers"].toArray();
        for (std::size_t index = 0; index < providerIds.size(); ++index) {
            const auto id = QString::fromLatin1(providerIds[index]);
            const auto enabled = response.data[id];
            available_[index] = enabled.isBool() ? enabled.toBool() : advertised.contains(QJsonValue(id));
        }
        const bool anyAvailable = std::ranges::any_of(available_, [](bool enabled) { return enabled; });
        showPhase(Phase::Ready, anyAvailable ? tr("请选择登录方式，然后在浏览器中完成授权。") :
                                             tr("账号服务暂未开放第三方账号登录。"));
    });
}

void OAuthLoginDialog::start(const QString& provider)
{
    if (phase_ != Phase::Ready || !api_) return;
    showPhase(Phase::Starting, tr("正在发起授权…"));
    auto* reply = api_->post(api_->sameOrigin(startEndpoint), {
        {"provider", provider}, {"platform", oauthPlatform},
        {"device_id", identity_["device_id"]}, {"device_name", identity_["device_name"]},
        {"device_secret", identity_["device_secret"]},
        {"os_version", identity_["os_version"].toString(QStringLiteral("Linux ") + QSysInfo::kernelVersion())},
    });
    if (!reply) {
        fail(tr("无法发起授权，请稍后重试。"));
        return;
    }

    // The service may create the authorization while the dialog is closing.
    // Let this response arrive so an abandoned authorization can be cancelled.
    connect(reply, &QNetworkReply::finished, reply,
            [dialog = QPointer(this), api = api_, reply, provider] {
        const Response response(reply);
        reply->deleteLater();
        if (!response.ok) {
            if (dialog && dialog->phase_ == Phase::Starting) {
                dialog->fail(response.code == 1014 || response.code == 5007 ?
                             tr("此登录方式暂不可用，请选择其他登录方式。") :
                             tr("无法发起授权，请稍后重试。"));
            }
            return;
        }
        if (dialog && dialog->phase_ == Phase::Starting) {
            dialog->authorizationStarted(provider, response.data);
        } else if (api) {
            cancelAuthorization(*api, response.data["state"].toString(), pollSecret(response.data));
        }
    });
}

void OAuthLoginDialog::authorizationStarted(const QString& provider, const QJsonObject& data)
{
    if (!api_) return;
    provider_ = provider;
    state_ = data["state"].toString();
    pollSecret_ = pollSecret(data);
    authorizeUrl_ = browserUrl(*api_, provider, data["authorize_url"].toString());
    pollUrl_ = api_->sameOrigin(data["poll_url"].toString());
    const int expires = data["expires_in"].toInt(300);
    if (data["provider"].toString() != provider || state_.isEmpty() || pollSecret_.isEmpty() ||
        authorizeUrl_.isEmpty() || pollUrl_.path(QUrl::FullyEncoded) != QStringLiteral("/api/auth/oauth/status") ||
        expires <= 0) {
        fail(tr("账号服务返回了无效的授权会话，请重试。"));
        return;
    }
    pollInterval_ = std::clamp(data["poll_interval_ms"].toInt(1200), 1000, 5000);
    expiryTimer_.start(std::min(expires, 600) * 1000);
    showPhase(Phase::Authorizing, tr("请在浏览器中完成授权。"));
    pollTimer_.start(pollInterval_);
    openBrowser();
}

void OAuthLoginDialog::openBrowser()
{
    if (phase_ != Phase::Authorizing) return;
    const bool opened = QDesktopServices::openUrl(authorizeUrl_);
    status_->setText(opened ? tr("请在浏览器中完成授权。") :
                             tr("无法打开浏览器，请确认已设置默认浏览器后重试。"));
}

void OAuthLoginDialog::poll()
{
    if (phase_ != Phase::Authorizing || !api_) return;
    auto* reply = api_->get(pollUrl_, secretHeader, pollSecret_);
    if (!reply) {
        fail(tr("授权会话已失效，请重试。"));
        return;
    }
    watchReply(reply, [this](QNetworkReply* finished) {
        const Response response(finished);
        if (response.status == 0 || response.status == 408 || response.status == 429 || response.status >= 500) {
            if (++pollErrors_ == 10) {
                fail(tr("暂时无法连接账号服务，请检查网络后重试。"));
                return;
            }
            status_->setText(tr("正在重新连接账号服务…"));
            pollTimer_.start(std::max(pollInterval_, std::clamp(response.retryAfter, 0, 600) * 1000));
            return;
        }

        if (std::exchange(pollErrors_, 0) != 0) status_->setText(tr("请在浏览器中完成授权。"));
        const auto intent = response.data["intent"].toString(QStringLiteral("login"));
        const auto provider = response.data["provider"].toString();
        const auto state = response.data["state"].toString().toLower();
        if (intent != QStringLiteral("login") || (!provider.isEmpty() && provider != provider_)) {
            fail(tr("账号服务返回了无效的授权会话，请重试。"));
            return;
        }
        const auto token = response.data["two_fa_token"].toString().trimmed();
        if ((response.code == 102 || (response.ok && state == QStringLiteral("two_fa_required"))) &&
            !token.isEmpty()) {
            pollTimer_.stop();
            expiryTimer_.stop();
            authorizeUrl_.clear();
            pollUrl_.clear();
            twoFaToken_ = token;
            showPhase(Phase::TwoFactor, tr("请打开验证器，输入当前的 6 位动态验证码。"));
            code_->setFocus();
        } else if (response.ok && state == QStringLiteral("completed")) {
            complete(response.data["session"].toObject());
        } else if (response.code == 101 || (response.ok && state == QStringLiteral("pending"))) {
            pollTimer_.start(pollInterval_);
        } else if (response.code == 3017 || state == QStringLiteral("expired")) {
            fail(tr("授权已过期，请重新选择登录方式。"));
        } else if (state == QStringLiteral("cancelled")) {
            fail(tr("已取消授权。"));
        } else {
            fail(tr("授权未完成，请重新选择登录方式。"));
        }
    });
}

void OAuthLoginDialog::verifyCode()
{
    if (phase_ != Phase::TwoFactor || !api_) return;
    if (!code_->hasAcceptableInput()) {
        status_->setText(tr("请输入 6 位动态验证码。"));
        return;
    }
    showPhase(Phase::Verifying, tr("正在验证动态验证码…"));
    auto* reply = api_->post(api_->sameOrigin(verifyEndpoint), {{"two_fa_token", twoFaToken_}, {"code", code_->text()}});
    if (!reply) {
        fail(tr("无法连接账号服务，请重新选择登录方式。"));
        return;
    }
    watchReply(reply, [this](QNetworkReply* finished) {
        const Response response(finished);
        if (response.ok) {
            complete(response.data);
            return;
        }
        if (response.code == 3020 || response.status == 410) {
            fail(tr("双重验证已过期，请重新选择登录方式。"));
            return;
        }
        if (response.code == 100) {
            fail(tr("账号服务要求额外安全验证，请尝试使用邮箱登录。"));
            return;
        }
        showPhase(Phase::TwoFactor, response.code == 3019 ? tr("动态验证码不正确，请重试。") :
                                                          tr("验证失败，请稍后重试。"));
        code_->selectAll();
        code_->setFocus();
    });
}

void OAuthLoginDialog::clearAuthorization(bool cancel)
{
    pollTimer_.stop();
    expiryTimer_.stop();
    if (auto* pending = reply_.data()) {
        reply_ = nullptr;
        disconnect(pending, nullptr, this, nullptr);
        pending->abort();
        pending->deleteLater();
    }
    if (cancel && api_) cancelAuthorization(*api_, state_, pollSecret_);
    provider_.clear();
    state_.clear();
    pollSecret_.clear();
    pollErrors_ = 0;
    authorizeUrl_.clear();
    pollUrl_.clear();
    twoFaToken_.clear();
    code_->clear();
}

void OAuthLoginDialog::fail(const QString& message)
{
    clearAuthorization(true);
    showPhase(Phase::Ready, message);
}

void OAuthLoginDialog::complete(const QJsonObject& session)
{
    if (!validSession(session)) {
        fail(tr("账号服务未返回完整的登录凭证，请重试。"));
        return;
    }
    clearAuthorization(false);
    phase_ = Phase::Closed;
    const QPointer guard(this);
    emit sessionReady(session);
    if (guard) accept();
}

void OAuthLoginDialog::shutdown()
{
    if (phase_ == Phase::Closed) return;
    phase_ = Phase::Closed;
    clearAuthorization(true);
}
