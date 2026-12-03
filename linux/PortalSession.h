#pragma once

#include <QByteArray>
#include <QDBusConnection>
#include <QObject>
#include <QPoint>
#include <QSize>
#include <QVariant>

#include <array>
#include <optional>

class QDBusMessage;

class PortalSession final : public QObject
{
    Q_OBJECT

public:
    explicit PortalSession(QObject* parent = nullptr);
    ~PortalSession() override;

    void begin(bool allowInput, std::optional<QPoint> screenPosition = std::nullopt);
    void close();
    void input(const QByteArray& packet);

signals:
    // The receiver takes ownership of the file descriptor.
    void ready(int pipewireFd, quint32 nodeId);
    void failed(const QString& message);
    void closed();

private slots:
    void requestResponse(uint response, const QVariantMap& results, const QDBusMessage& message);
    void sessionClosed(const QVariantMap&, const QDBusMessage& message);

private:
    enum class Stage { Idle, Creating, SelectingDevices, SelectingSources, Starting, Opening, Ready };

    void request(Stage stage, const QString& interface, const QString& member,
                 QVariantList arguments, QVariantMap options = {});
    bool watchRequest(const QString& path);
    void unwatchRequest();
    void selectSources();
    void openPipeWire(const QVariantMap& results);
    void fail(const QString& message);
    void reset();
    void notify(const QString& member, const QVariantList& arguments);
    void key(quint16 vk, int code, bool down);
    void button(unsigned index, bool down);
    void releaseInputs();
    bool acceptAction(quint8 flags, quint16 sequence);

    QDBusConnection bus_;
    Stage stage_ = Stage::Idle;
    quint64 generation_ = 0;
    bool allowInput_ = false;
    std::optional<QPoint> screenPosition_;
    QString senderPath_;
    QString sessionPath_;
    QString requestPath_;
    quint32 nodeId_ = 0;
    quint32 devices_ = 0;
    QSize logicalSize_;
    std::array<int, 256> heldKeys_{};
    std::array<bool, 5> heldButtons_{};
    quint16 lastAction_ = 0;
    int scrollX_ = 0;
    int scrollY_ = 0;
};
