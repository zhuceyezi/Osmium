#pragma once

#include <QDBusConnection>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QUrl>

class DesktopIntegration final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.OsmiumRemote.Osmium")

public:
    enum class Startup { Primary, Forwarded, Failed };

    explicit DesktopIntegration(const QUrl& endpoint);
    Startup start(bool openAccount, bool explicitServer);
    bool canHideToTray() const;
    void setSharingStatus(bool ready, bool controlled);

signals:
    void showRequested(bool openAccount);
    void quitRequested();

public slots:
    Q_SCRIPTABLE bool ActivateWindow(bool openAccount, const QString& server);

private:
    QUrl endpoint_;
    QDBusConnection bus_;
    QMenu menu_;
    QSystemTrayIcon tray_;
};
