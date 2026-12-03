#include "DesktopIntegration.h"

#include <QAction>
#include <QApplication>
#include <QDBusMessage>

namespace {
const auto service = QStringLiteral("io.github.OsmiumRemote.Osmium");
const auto objectPath = QStringLiteral("/io/github/OsmiumRemote/Osmium");
}

DesktopIntegration::DesktopIntegration(const QUrl& endpoint)
    : endpoint_(endpoint), bus_(QDBusConnection::sessionBus())
{
    auto* show = menu_.addAction(tr("显示 Osmium"));
    menu_.setDefaultAction(show);
    auto* quit = menu_.addAction(tr("退出 Osmium"));
    connect(show, &QAction::triggered, this, [this] { emit showRequested(false); });
    connect(quit, &QAction::triggered, this, &DesktopIntegration::quitRequested);
    tray_.setIcon(QApplication::windowIcon());
    tray_.setContextMenu(&menu_);
    setSharingStatus(false, false);
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            emit showRequested(false);
    });
}

DesktopIntegration::Startup DesktopIntegration::start(bool openAccount, bool explicitServer)
{
    if (bus_.isConnected()) {
        if (!bus_.registerObject(objectPath, this, QDBusConnection::ExportScriptableSlots)) {
            qWarning("%s", qPrintable(tr("无法注册 Osmium 的桌面激活入口。")));
            return Startup::Failed;
        }

        if (!bus_.registerService(service)) {
            auto request = QDBusMessage::createMethodCall(service, objectPath, service, "ActivateWindow");
            request.setArguments({openAccount, explicitServer ? endpoint_.toString(QUrl::FullyEncoded) : QString()});
            const auto response = bus_.call(request, QDBus::Block, 3000);
            if (response.type() == QDBusMessage::ReplyMessage) {
                if (response.arguments().value(0).toBool()) return Startup::Forwarded;
                qWarning("%s", qPrintable(tr("Osmium 已连接另一台信令服务器，请从托盘退出后再切换。")));
                return Startup::Failed;
            }
            // A previous instance can exit between the name request and the activation call.
            if (!bus_.registerService(service)) {
                qWarning("%s", qPrintable(tr("无法唤回正在运行的 Osmium，请使用托盘图标。")));
                return Startup::Failed;
            }
        }
    }
    tray_.show();
    return Startup::Primary;
}

bool DesktopIntegration::ActivateWindow(bool openAccount, const QString& server)
{
    if (!server.isEmpty() && QUrl(server) != endpoint_) return false;
    emit showRequested(openAccount);
    return true;
}

bool DesktopIntegration::canHideToTray() const
{
    return tray_.isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

void DesktopIntegration::setSharingStatus(bool ready, bool controlled)
{
    const auto label = controlled ? tr("Osmium · 本机被控中") :
                       ready ? tr("Osmium · 等待连接") : QStringLiteral("Osmium");
    if (tray_.toolTip() != label) tray_.setToolTip(label);
}
