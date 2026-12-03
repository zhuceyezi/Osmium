#pragma once

#include <QNetworkAccessManager>
#include <QUrl>

class QJsonObject;
class QNetworkReply;

class AccountApi final : public QObject
{
public:
    static constexpr qint64 maxResponseBytes = 256 * 1024;

    explicit AccountApi(const QUrl& signalingUrl, QObject* parent = nullptr);

    QUrl sameOrigin(const QString& url) const;
    QNetworkReply* get(const QUrl& url, const QByteArray& header = {}, const QByteArray& secret = {});
    QNetworkReply* post(const QUrl& url, const QJsonObject& body,
                        const QByteArray& header = {}, const QByteArray& secret = {});

private:
    QNetworkRequest request(const QUrl& url, const QByteArray& header, const QByteArray& secret) const;
    static QNetworkReply* limitResponse(QNetworkReply* reply);

    QUrl origin_;
    QNetworkAccessManager network_;
};
