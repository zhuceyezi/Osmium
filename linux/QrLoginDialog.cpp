#include "QrLoginDialog.h"

#include "AccountApi.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <qrencode.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

constexpr int captchaRequired = 100;
constexpr int challengePending = 101;
constexpr int qrExpired = 3011;
constexpr int qrNotFound = 3012;
constexpr int qrCancelled = 3016;
constexpr auto qrPollHeader = "X-QR-Poll-Secret";
constexpr auto challengePollHeader = "X-Challenge-Secret";

QJsonObject readEnvelope(QNetworkReply* reply)
{
    const auto body = reply->read(AccountApi::maxResponseBytes + 1);
    if (body.size() > AccountApi::maxResponseBytes) return {};
    return QJsonDocument::fromJson(body).object();
}

QByteArray readSecret(const QJsonObject& data, const QString& key)
{
    const auto secret = data.value(key).toString().toUtf8();
    if (secret.size() > 4096 || !std::all_of(secret.cbegin(), secret.cend(), [](unsigned char c) {
            return c >= 0x21 && c <= 0x7e;
        })) return {};
    return secret;
}

void cancelSession(AccountApi& api, const QString& id, const QByteArray& secret)
{
    if (id.isEmpty() || secret.isEmpty()) return;
    if (auto* reply = api.post(api.sameOrigin(QStringLiteral("/api/auth/qr/cancel")),
                               {{QStringLiteral("qid"), id}}, qrPollHeader, secret)) {
        QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
}

}

class QrLoginDialog::QrImage final : public QLabel
{
public:
    explicit QrImage(QWidget* parent) : QLabel(parent)
    {
        setObjectName(QStringLiteral("qrLoginImage"));
        setFixedSize(240, 240);
        setAlignment(Qt::AlignCenter);
    }

    bool setCode(const QByteArray& payload)
    {
        const std::unique_ptr<QRcode, decltype(&QRcode_free)> code(
            QRcode_encodeData(static_cast<int>(payload.size()),
                              reinterpret_cast<const unsigned char*>(payload.constData()), 0, QR_ECLEVEL_M),
            QRcode_free);
        if (!code) return false;

        constexpr int quietZone = 4;
        const int size = code->width + 2 * quietZone;
        modules_ = QImage(size, size, QImage::Format_RGB32);
        if (modules_.isNull()) return false;
        modules_.fill(Qt::white);
        for (int y = 0; y < code->width; ++y) {
            auto* row = reinterpret_cast<QRgb*>(modules_.scanLine(y + quietZone));
            for (int x = 0; x < code->width; ++x) {
                if (code->data[y * code->width + x] & 1) row[x + quietZone] = qRgb(0, 0, 0);
            }
        }
        return true;
    }

    void showCode()
    {
        setText({});
        codeVisible_ = true;
        update();
    }

    void showPlaceholder(const QString& text, bool retainCode = false)
    {
        codeVisible_ = false;
        if (!retainCode) modules_ = {};
        setText(text);
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QLabel::paintEvent(event);
        if (!codeVisible_ || modules_.isNull()) return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const qreal dpr = painter.device()->devicePixelRatioF();
        const int scale = static_cast<int>(width() * dpr) / modules_.width();
        const qreal side = modules_.width() * scale / dpr;
        const qreal offset = std::floor((width() - side) * dpr / 2) / dpr;
        painter.fillRect(rect(), Qt::white);
        painter.drawImage(QRectF(offset, offset, side, side), modules_);
    }

private:
    QImage modules_;
    bool codeVisible_ = false;
};

QrLoginDialog::QrLoginDialog(AccountApi& api, const QJsonObject& identity, QWidget* parent)
    : QDialog(parent), api_(&api), identity_(identity)
{
    setWindowTitle(tr("Osmium 扫码登录"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 20);
    layout->setSpacing(12);
    layout->setSizeConstraint(QLayout::SetFixedSize);

    image_ = new QrImage(this);
    layout->addWidget(image_, 0, Qt::AlignHCenter);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("qrLoginStatus"));
    status_->setAlignment(Qt::AlignCenter);
    status_->setWordWrap(true);
    status_->setFixedHeight(2 * status_->fontMetrics().lineSpacing());
    layout->addWidget(status_);

    countdown_ = new QLabel(this);
    countdown_->setAlignment(Qt::AlignCenter);
    countdown_->setProperty("role", QStringLiteral("secondary"));
    countdown_->setFixedHeight(countdown_->fontMetrics().lineSpacing());
    layout->addWidget(countdown_);

    auto* buttons = new QHBoxLayout;
    refresh_ = new QPushButton(tr("刷新二维码"), this);
    refresh_->setObjectName(QStringLiteral("qrLoginRefresh"));
    refresh_->setAutoDefault(false);
    verify_ = new QPushButton(tr("在浏览器中验证"), this);
    verify_->setObjectName(QStringLiteral("qrLoginVerify"));
    verify_->setAutoDefault(false);
    auto verifySize = verify_->sizePolicy();
    verifySize.setRetainSizeWhenHidden(true);
    verify_->setSizePolicy(verifySize);
    verify_->hide();
    auto* close = new QPushButton(tr("取消"), this);
    close->setObjectName(QStringLiteral("qrLoginClose"));
    close->setAutoDefault(false);
    const int buttonWidth = refresh_->sizeHint().width() + verify_->sizeHint().width() +
        close->sizeHint().width() + 2 * layout->spacing();
    status_->setFixedWidth(std::max(332, buttonWidth));
    buttons->addWidget(refresh_);
    buttons->addWidget(verify_);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(refresh_, &QPushButton::clicked, this, &QrLoginDialog::start);
    connect(verify_, &QPushButton::clicked, this, &QrLoginDialog::openVerification);
    connect(close, &QPushButton::clicked, this, &QrLoginDialog::reject);
    pollTimer_.setSingleShot(true);
    connect(&pollTimer_, &QTimer::timeout, this, &QrLoginDialog::poll);
    countdownTimer_.setInterval(1000);
    connect(&countdownTimer_, &QTimer::timeout, this, &QrLoginDialog::updateCountdown);

    QTimer::singleShot(0, this, &QrLoginDialog::start);
}

QrLoginDialog::~QrLoginDialog()
{
    stop(true);
}

void QrLoginDialog::done(int result)
{
    closing_ = true;
    stop(true);
    QDialog::done(result);
}

void QrLoginDialog::start()
{
    if (closing_ || step_ == Step::Creating) return;
    stop(true);
    status_->setText(tr("正在生成二维码…"));
    image_->showPlaceholder({});
    refresh_->setEnabled(false);
    step_ = Step::Creating;

    auto* reply = api_ ? api_->post(api_->sameOrigin(QStringLiteral("/api/auth/qr/create")), identity_) : nullptr;
    if (!reply) {
        finishWithStatus(tr("请检查账户服务地址"));
        return;
    }
    request_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { handleReply(reply); });
}

void QrLoginDialog::stop(bool cancelRemote)
{
    pollTimer_.stop();
    countdownTimer_.stop();
    if (auto* reply = request_.data()) {
        request_.clear();
        disconnect(reply, nullptr, this, nullptr);
        if (api_ && (step_ == Step::Creating || step_ == Step::Challenge)) {
            // A request already at the server can still issue a QR after the user leaves.
            connect(reply, &QNetworkReply::finished, reply, [api = api_, reply] {
                const auto result = readEnvelope(reply);
                if (api && result.value(QStringLiteral("ok")).toBool()) {
                    const auto data = result.value(QStringLiteral("data")).toObject();
                    cancelSession(*api, data.value(QStringLiteral("qr_id")).toString(),
                                  readSecret(data, QStringLiteral("poll_secret")));
                }
                reply->deleteLater();
            });
        } else {
            reply->abort();
            reply->deleteLater();
        }
    }
    if (api_ && cancelRemote) cancelSession(*api_, qrId_, pollSecret_);
    step_ = Step::Idle;
    qrId_.clear();
    pollUrl_.clear();
    pollSecret_.clear();
    verificationUrl_.clear();
    verify_->hide();
    countdown_->clear();
    image_->showPlaceholder({});
}

void QrLoginDialog::finishWithStatus(const QString& status, bool cancelRemote)
{
    stop(cancelRemote);
    refresh_->setEnabled(true);
    status_->setText(status);
}

void QrLoginDialog::updateCountdown()
{
    const qint64 remaining = deadline_.remainingTime();
    if (remaining <= 0) {
        finishWithStatus(step_ == Step::Challenge ? tr("安全验证已过期，请刷新二维码")
                                                  : tr("二维码已过期，请刷新二维码"));
        return;
    }
    countdown_->setText(tr("剩余 %1 秒").arg((remaining + 999) / 1000));
}

void QrLoginDialog::poll()
{
    updateCountdown();
    if (step_ == Step::Idle) return;

    auto* reply = api_ ? api_->get(pollUrl_, step_ == Step::Challenge ? challengePollHeader : qrPollHeader,
                                   pollSecret_) : nullptr;
    if (!reply) {
        finishWithStatus(tr("扫码会话无效，请刷新二维码"), true);
        return;
    }
    request_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { handleReply(reply); });
}

void QrLoginDialog::handleReply(QNetworkReply* reply)
{
    const auto httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto result = readEnvelope(reply);
    const auto code = result.value(QStringLiteral("code")).toInt();
    const auto data = result.value(QStringLiteral("data")).toObject();
    const bool ok = reply->error() == QNetworkReply::NoError && httpStatus >= 200 && httpStatus < 300 &&
        result.value(QStringLiteral("ok")).toBool();
    request_.clear();
    reply->deleteLater();

    if (step_ == Step::Creating) {
        if (httpStatus == 202 && code == captchaRequired) {
            startChallenge(result.value(QStringLiteral("challenge")).toObject(data));
        } else if (ok) {
            startScan(data);
        } else if (httpStatus == 426) {
            finishWithStatus(tr("账户服务要求更新 Osmium"));
        } else if (httpStatus == 0 || httpStatus >= 500) {
            finishWithStatus(tr("暂时无法连接账户服务，请刷新二维码重试"));
        } else {
            finishWithStatus(tr("生成二维码失败，请重试"));
        }
        return;
    }

    const bool challenge = step_ == Step::Challenge;
    if (httpStatus == 0 || httpStatus >= 500 || code == challengePending ||
        (challenge && result.value(QStringLiteral("status")).toString() == QStringLiteral("pending"))) {
        pollTimer_.start(pollIntervalMs_);
        return;
    }
    if (ok) {
        if (challenge) startScan(data);
        else updateScan(data);
    } else if (code == qrExpired || code == qrNotFound) {
        finishWithStatus(tr("二维码已过期，请刷新二维码"));
    } else if (code == qrCancelled) {
        finishWithStatus(tr("已取消本次扫码登录，请刷新二维码"));
    } else {
        finishWithStatus(challenge ? tr("安全验证失败，请刷新二维码") : tr("扫码登录失败，请刷新二维码"), true);
    }
}

void QrLoginDialog::startChallenge(const QJsonObject& challenge)
{
    verificationUrl_ = api_->sameOrigin(challenge.value(QStringLiteral("captcha_url")).toString());
    auto poll = challenge.value(QStringLiteral("poll_url")).toString();
    if (poll.isEmpty()) {
        const auto id = challenge.value(QStringLiteral("challenge_id")).toString();
        if (!id.isEmpty()) poll = QStringLiteral("/api/challenge/") + QString::fromLatin1(QUrl::toPercentEncoding(id));
    }
    pollUrl_ = api_->sameOrigin(poll);
    pollSecret_ = readSecret(challenge, QStringLiteral("challenge_secret"));
    if (verificationUrl_.isEmpty() || pollUrl_.isEmpty() || pollSecret_.isEmpty()) {
        finishWithStatus(tr("无法开始安全验证，请刷新二维码"));
        return;
    }

    step_ = Step::Challenge;
    const int seconds = std::clamp(challenge.value(QStringLiteral("expires_in")).toInt(300), 1, 600);
    deadline_ = QDeadlineTimer(seconds * 1000);
    pollIntervalMs_ = 1200;
    status_->setText(tr("请在浏览器中完成安全验证"));
    refresh_->setEnabled(true);
    verify_->show();
    pollTimer_.start(pollIntervalMs_);
    countdownTimer_.start();
    updateCountdown();
}

void QrLoginDialog::startScan(const QJsonObject& data)
{
    qrId_ = data.value(QStringLiteral("qr_id")).toString();
    pollSecret_ = readSecret(data, QStringLiteral("poll_secret"));
    pollUrl_ = api_->sameOrigin(data.value(QStringLiteral("poll_url")).toString());
    const auto scanUrl = data.value(QStringLiteral("qr_url")).toString();
    const auto checkedUrl = api_->sameOrigin(scanUrl);
    if (qrId_.isEmpty() || pollSecret_.isEmpty() || pollUrl_.isEmpty() || scanUrl.size() > 2048 ||
        QUrl(scanUrl, QUrl::StrictMode).isRelative() || checkedUrl.path() != QStringLiteral("/qr/login") ||
        !image_->setCode(scanUrl.toUtf8())) {
        finishWithStatus(tr("无法生成可用的二维码，请重试"), true);
        return;
    }

    const auto expiresAt = data.value(QStringLiteral("expires_at")).toInteger();
    const int seconds = std::clamp(data.value(QStringLiteral("expires_in")).toInt(120), 30, 600);
    const qint64 lifetime = expiresAt > 0
        ? std::clamp<qint64>(expiresAt - QDateTime::currentMSecsSinceEpoch(), 0, 600000)
        : 1000 * seconds;
    deadline_ = QDeadlineTimer(lifetime);
    pollIntervalMs_ = std::clamp(data.value(QStringLiteral("poll_interval_ms")).toInt(1500), 1000, 5000);
    step_ = Step::Scan;
    verificationUrl_.clear();
    verify_->hide();
    refresh_->setEnabled(true);
    updateScan({{QStringLiteral("state"), QStringLiteral("pending")}});
    if (step_ == Step::Scan) countdownTimer_.start();
}

void QrLoginDialog::updateScan(const QJsonObject& data)
{
    const auto state = data.value(QStringLiteral("state")).toString();
    if (state == QStringLiteral("confirmed")) {
        const auto session = data.value(QStringLiteral("session")).toObject();
        if (session.value(QStringLiteral("stoken")).toString().isEmpty() ||
            session.value(QStringLiteral("ltoken")).toString().isEmpty()) {
            finishWithStatus(tr("登录凭证缺失，请刷新二维码"));
            return;
        }
        const QPointer<QrLoginDialog> dialog(this);
        closing_ = true;
        stop(false);
        emit sessionReady(session);
        if (dialog && isVisible()) accept();
        return;
    }

    if (state == QStringLiteral("expired")) {
        finishWithStatus(tr("二维码已过期，请刷新二维码"));
        return;
    }
    if (state == QStringLiteral("cancelled")) {
        finishWithStatus(tr("已取消本次扫码登录，请刷新二维码"));
        return;
    }
    if (state == QStringLiteral("pending")) {
        image_->showCode();
        status_->setText(tr("请使用手机端 Osmium 扫码"));
    } else if (state == QStringLiteral("scanned")) {
        image_->showPlaceholder(QStringLiteral("✓"), true);
        status_->setText(tr("已扫码，请在手机端完成安全验证"));
    } else if (state == QStringLiteral("awaiting_confirm")) {
        image_->showPlaceholder(QStringLiteral("✓"), true);
        status_->setText(tr("请在手机端确认登录"));
    } else {
        finishWithStatus(tr("扫码登录状态无效，请刷新二维码"), true);
        return;
    }

    const int seconds = data.value(QStringLiteral("expires_in")).toInt();
    if (seconds > 0) deadline_ = QDeadlineTimer(1000 * std::min(seconds, 600));
    updateCountdown();
    if (step_ == Step::Scan) pollTimer_.start(pollIntervalMs_);
}

void QrLoginDialog::openVerification()
{
    if (step_ == Step::Challenge && !QDesktopServices::openUrl(verificationUrl_)) {
        status_->setText(tr("无法打开浏览器，请再次点击验证"));
    }
}
