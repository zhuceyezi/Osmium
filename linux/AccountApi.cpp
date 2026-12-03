#include "AccountApi.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>

AccountApi::AccountApi(const QUrl& signalingUrl, QObject* parent) : QObject(parent)
{
    if (signalingUrl.scheme() != QStringLiteral("wss") || signalingUrl.host().isEmpty()) return;
    origin_.setScheme(QStringLiteral("https"));
    origin_.setHost(signalingUrl.host());
    origin_.setPort(signalingUrl.port());
    origin_.setPath(QStringLiteral("/"));
}

QUrl AccountApi::sameOrigin(const QString& value) const
{
    if (origin_.isEmpty() || value.isEmpty() || value.size() > 8192) return {};
    const auto resolved = origin_.resolved(QUrl(value, QUrl::StrictMode));
    if (!resolved.isValid() || resolved.scheme() != origin_.scheme() ||
        resolved.host() != origin_.host() || resolved.port(443) != origin_.port(443) ||
        resolved.authority().contains('@') || resolved.hasFragment()) return {};
    return resolved;
}

QNetworkRequest AccountApi::request(const QUrl& url, const QByteArray& header, const QByteArray& secret) const
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Osmium-Linux/1.3.0.0");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("X-Client-Version", "1.3.0.0");
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(15000);
    if (!header.isEmpty()) request.setRawHeader(header, secret);
    return request;
}

QNetworkReply* AccountApi::limitResponse(QNetworkReply* reply)
{
    reply->setReadBufferSize(maxResponseBytes + 1);
    connect(reply, &QIODevice::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > maxResponseBytes) reply->abort();
    });
    return reply;
}

QNetworkReply* AccountApi::get(const QUrl& url, const QByteArray& header, const QByteArray& secret)
{
    const auto resolved = sameOrigin(url.toString(QUrl::FullyEncoded));
    if (resolved.isEmpty()) return nullptr;
    return limitResponse(network_.get(request(resolved, header, secret)));
}

QNetworkReply* AccountApi::post(const QUrl& url, const QJsonObject& body,
                                 const QByteArray& header, const QByteArray& secret)
{
    const auto resolved = sameOrigin(url.toString(QUrl::FullyEncoded));
    if (resolved.isEmpty()) return nullptr;
    return limitResponse(network_.post(request(resolved, header, secret),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact)));
}
