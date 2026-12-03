#pragma once

#include <QUrl>
#include <QWidget>

class QAction;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QVBoxLayout;

class DesktopShell : public QWidget
{
    Q_OBJECT

public:
    explicit DesktopShell(const QUrl& endpoint);

protected:
    enum Page { Home, Assist, QuickLaunch, Gamepad, Account, Settings };

    bool eventFilter(QObject* watched, QEvent* event) override;
    void showPage(Page page);
    void postStatus(const QString& message);
    void setHomeStatus(const QString& device, bool online, bool controlled);
    void setAccountName(const QString& name);
    void addRecentDevice(const QString& id, const QString& name);
    void syncInputButton();
    static QString displayId(const QString& id);

    QLabel* networkStatus_ = nullptr;
    QLabel* accountState_ = nullptr;
    QWidget* loginPrompt_ = nullptr;
    QLabel* deviceLabel_ = nullptr;
    QLabel* codeLabel_ = nullptr;
    QLineEdit* loginKey_ = nullptr;
    QPushButton* loginButton_ = nullptr;
    QPushButton* qrLoginButton_ = nullptr;
    QPushButton* emailLoginButton_ = nullptr;
    QPushButton* oauthLoginButton_ = nullptr;
    QPushButton* shareButton_ = nullptr;
    QPushButton* showCode_ = nullptr;
    QPushButton* refreshCode_ = nullptr;
    QPushButton* copyCode_ = nullptr;
    QAction* reconnectAction_ = nullptr;
    QPushButton* connectButton_ = nullptr;
    QLineEdit* target_ = nullptr;
    QLineEdit* code_ = nullptr;
    QCheckBox* allowInput_ = nullptr;
    QCheckBox* viewOnly_ = nullptr;
    QComboBox* screen_ = nullptr;
    QComboBox* verification_ = nullptr;
    QComboBox* resolution_ = nullptr;
    QComboBox* frameRate_ = nullptr;

private:
    QWidget* homePage();
    QWidget* assistPage();
    QWidget* accountPage();
    QWidget* settingsPage(const QUrl& endpoint);
    QWidget* featurePage(const QString& title, const QString& availability, bool shortcut);
    QPushButton* navButton(Page page, const QString& label, ushort icon);
    void setNavLabel(Page page, const QString& text);
    QPushButton* iconButton(const QString& label, ushort icon, bool text = false);
    void setIcon(QPushButton* button, ushort glyph);
    void captureSettings();
    void readHistory();
    void storeHistory() const;
    void applyTheme();

    QStackedWidget* pages_ = nullptr;
    QButtonGroup* navigation_ = nullptr;
    QTabWidget* settingsTabs_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* online_ = nullptr;
    QLabel* activeShare_ = nullptr;
    QPushButton* inputButton_ = nullptr;
    QListWidget* recent_ = nullptr;
    QPushButton* clearRecent_ = nullptr;
    QString iconFamily_;
    bool dark_ = false;
};
