#include "DesktopShell.h"

#include <array>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#include <QStyleOptionFocusRect>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
bool darkTheme()
{
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark || (scheme == Qt::ColorScheme::Unknown &&
        QGuiApplication::palette().color(QPalette::Window).lightness() < 128);
}

class ShareSwitch final : public QPushButton
{
public:
    explicit ShareSwitch(const QString& name)
    {
        setCheckable(true);
        setFixedSize(42, 26);
        setAccessibleName(name);
        setToolTip(name);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const bool dark = darkTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF track(2, 4, 38, 18);
        const auto blue = QColor(dark ? "#60cdff" : "#0067c0");
        auto fill = isChecked() ? blue : QColor(dark ? "#303640" : "#edf1f5");
        if (isEnabled() && underMouse()) fill = dark ? fill.lighter(115) : fill.darker(108);
        if (isDown()) fill = dark ? fill.lighter(125) : fill.darker(120);
        if (!isEnabled()) painter.setOpacity(0.50);
        painter.setPen(QPen(isChecked() ? fill : QColor(dark ? "#818a97" : "#758291"), 1));
        painter.setBrush(fill);
        painter.drawRoundedRect(track, 9, 9);
        painter.setPen(Qt::NoPen);
        painter.setBrush(isChecked() ? QColor(dark ? "#142737" : "#ffffff") :
                                      QColor(dark ? "#e0e7ee" : "#485566"));
        painter.drawEllipse(QRectF(isChecked() ? 25 : 7, 8, 10, 10));
        if (hasFocus()) {
            QStyleOptionFocusRect focus;
            focus.initFrom(this);
            focus.rect = rect();
            style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this);
        }
    }
};

QLabel* label(const QString& text, const char* role = "")
{
    auto* result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    if (*role) result->setProperty("role", role);
    return result;
}

QLabel* note(const QString& text)
{
    auto* result = label(text, "secondary");
    result->setWordWrap(true);
    return result;
}

QVBoxLayout* card(QVBoxLayout* parent, const char* role = "card")
{
    auto* frame = new QFrame;
    frame->setProperty("role", role);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    parent->addWidget(frame);
    return layout;
}

QVBoxLayout* pageLayout(QWidget* widget, const QString& title)
{
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(24, 20, 24, 22);
    layout->setSpacing(16);
    layout->addWidget(label(title, "title"));
    return layout;
}

QWidget* scrollPage(QWidget* page)
{
    auto* area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(page);
    return area;
}

void field(QGridLayout* layout, int column, const QString& title, QWidget* input)
{
    auto* caption = label(title, "secondary");
    caption->setBuddy(input);
    layout->addWidget(caption, 0, column);
    layout->addWidget(input, 1, column);
}

QPushButton* button(const QString& text, const char* role = "")
{
    auto* result = new QPushButton(text);
    if (*role) result->setProperty("role", role);
    return result;
}
}

DesktopShell::DesktopShell(const QUrl& endpoint)
{
    setObjectName(QStringLiteral("osmiumShell"));
    setWindowTitle(QStringLiteral("Osmium"));
    setMinimumSize(820, 560);
    resize(1030, 720);

    const auto fontId = QFontDatabase::addApplicationFont(QStringLiteral(":/osmium/fluent.ttf"));
    iconFamily_ = QFontDatabase::applicationFontFamilies(fontId).value(0);
    navigation_ = new QButtonGroup(this);
    pages_ = new QStackedWidget;
    pages_->setObjectName(QStringLiteral("desktopPages"));

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* sidebar = new QFrame;
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(216);
    auto* nav = new QVBoxLayout(sidebar);
    nav->setContentsMargins(10, 11, 10, 12);
    nav->setSpacing(4);

    auto* brand = new QHBoxLayout;
    brand->setContentsMargins(12, 0, 0, 0);
    brand->setSpacing(9);
    auto* mark = label({});
    mark->setPixmap(QIcon(QStringLiteral(":/osmium/logo.png")).pixmap(QSize(22, 22), devicePixelRatioF()));
    brand->addWidget(mark);
    brand->addWidget(label(QStringLiteral("Osmium"), "brand"));
    brand->addStretch();
    nav->addLayout(brand);
    nav->addSpacing(13);
    nav->addWidget(label(tr("本机设备"), "navHeader"));
    nav->addWidget(navButton(Home, tr("本机"), 0xf35a));
    nav->addSpacing(12);
    nav->addWidget(label(tr("远程协助"), "navHeader"));
    nav->addWidget(navButton(Assist, tr("开始协助"), 0xeabb));
    nav->addWidget(navButton(QuickLaunch, tr("快速启动"), 0xf134));
    nav->addWidget(navButton(Gamepad, tr("手柄映射"), 0xeeb9));
    nav->addStretch();
    nav->addWidget(navButton(Account, tr("账户管理"), 0xf5be));
    nav->addWidget(navButton(Settings, tr("设置"), 0xf6aa));
    root->addWidget(sidebar);

    auto* content = new QFrame;
    content->setObjectName(QStringLiteral("content"));
    auto* pane = new QVBoxLayout(content);
    pane->setContentsMargins(0, 0, 0, 0);
    pane->setSpacing(0);
    pane->addWidget(pages_, 1);
    status_ = note({});
    status_->setObjectName(QStringLiteral("sessionStatus"));
    status_->setFixedHeight(44);
    status_->setContentsMargins(25, 3, 25, 3);
    status_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    pane->addWidget(status_);
    root->addWidget(content, 1);

    pages_->addWidget(scrollPage(homePage()));
    pages_->addWidget(scrollPage(assistPage()));
    pages_->addWidget(scrollPage(featurePage(tr("快速启动"), tr("Linux 版暂未接入远程应用启动。"), true)));
    pages_->addWidget(scrollPage(featurePage(tr("手柄映射"), tr("Linux 版暂未接入手柄映射。"), false)));
    pages_->addWidget(scrollPage(accountPage()));
    pages_->addWidget(scrollPage(settingsPage(endpoint)));
    readHistory();
    showPage(Home);
    applyTheme();
    qApp->installEventFilter(this);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged,
            this, [this] { applyTheme(); }, Qt::QueuedConnection);
}

bool DesktopShell::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == qApp && event->type() == QEvent::ApplicationPaletteChange)
        QMetaObject::invokeMethod(this, [this] { applyTheme(); }, Qt::QueuedConnection);
    return QWidget::eventFilter(watched, event);
}

QPushButton* DesktopShell::navButton(Page page, const QString& text, ushort icon)
{
    auto* item = iconButton(text, icon, true);
    item->setProperty("role", "nav");
    item->setFixedHeight(42);
    item->setCheckable(true);
    navigation_->addButton(item, page);
    connect(item, &QPushButton::clicked, this, [this, page] {
        if (page == Settings) settingsTabs_->setCurrentIndex(0);
        showPage(page);
    });
    return item;
}

QPushButton* DesktopShell::iconButton(const QString& text, ushort icon, bool showText)
{
    auto* result = button(showText ? text : QString(), showText ? "" : "icon");
    result->setAccessibleName(text);
    if (!showText) {
        result->setToolTip(text);
        result->setFixedSize(32, 32);
    }
    setIcon(result, icon);
    return result;
}

void DesktopShell::setIcon(QPushButton* button, ushort glyph)
{
    button->setProperty("glyph", glyph);
    if (iconFamily_.isEmpty()) return;
    const auto ratio = devicePixelRatioF();
    QPixmap icon(qRound(20 * ratio), qRound(20 * ratio));
    icon.setDevicePixelRatio(ratio);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::TextAntialiasing);
    QFont font(iconFamily_);
    font.setPixelSize(18);
    painter.setFont(font);
    const bool dark = darkTheme();
    painter.setPen(QColor(dark ? "#e6edf4" : "#25354a"));
    painter.drawText(QRect(0, 0, 20, 20), Qt::AlignCenter, QString(QChar(glyph)));
    painter.end();
    button->setIcon(QIcon(icon));
    button->setIconSize(QSize(20, 20));
}

QWidget* DesktopShell::homePage()
{
    auto* page = new QWidget;
    auto* layout = pageLayout(page, tr("本机"));
    auto* header = new QHBoxLayout;
    header->setSpacing(10);
    online_ = label(tr("离线"), "pill");
    online_->setFixedSize(62, 26);
    online_->setAlignment(Qt::AlignCenter);
    header->addWidget(online_);
    name_ = label({}, "deviceName");
    name_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    header->addWidget(name_, 1);

    auto* actions = new QMenu(page);
    actions->addAction(tr("打开远程协助"), this, [this] { showPage(Assist); });
    actions->addAction(tr("采集与安全"), this, [this] { captureSettings(); });
    actions->addAction(tr("开启或停止远程协助"), this, [this] { shareButton_->click(); });
    reconnectAction_ = actions->addAction(tr("重新连接设备"));
    auto* more = iconButton(tr("本机设备菜单"), 0xe825);
    more->setMenu(actions);
    header->addWidget(more);
    layout->addLayout(header);

    auto* hero = card(layout);
    hero->setContentsMargins(0, 0, 0, 0);
    hero->setSpacing(0);
    auto* preview = new QFrame;
    preview->setObjectName(QStringLiteral("devicePreview"));
    preview->setFixedHeight(240);
    auto* previewLayout = new QVBoxLayout(preview);
    activeShare_ = label({}, "shareState");
    activeShare_->setAlignment(Qt::AlignCenter);
    previewLayout->addWidget(activeShare_, 1);
    hero->addWidget(preview);

    auto* dock = new QHBoxLayout;
    dock->setContentsMargins(6, 0, 6, 0);
    dock->setSpacing(4);
    inputButton_ = iconButton(tr("键鼠可控"), 0xf4b9, true);
    auto* audio = iconButton(tr("声音"), 0xeb43, true);
    audio->setEnabled(false);
    audio->setToolTip(tr("Linux 版暂未接入系统声音共享"));
    auto* capture = iconButton(tr("采集参数"), 0xf6aa, true);
    auto* assist = iconButton(tr("远程协助"), 0xeabb, true);
    for (auto* action : {inputButton_, audio, capture, assist}) {
        action->setProperty("role", "dock");
        action->setFixedHeight(48);
        dock->addWidget(action, 1);
    }
    connect(inputButton_, &QPushButton::clicked, this, [this] { allowInput_->toggle(); });
    connect(capture, &QPushButton::clicked, this, [this] { captureSettings(); });
    connect(assist, &QPushButton::clicked, this, [this] { showPage(Assist); });
    hero->addLayout(dock);
    layout->addWidget(label(tr("快速启动"), "section"));
    auto* shortcut = button(tr("开始远程协助"), "shortcut");
    shortcut->setFixedHeight(48);
    connect(shortcut, &QPushButton::clicked, this, [this] { showPage(Assist); });
    layout->addWidget(shortcut);
    layout->addStretch();
    return page;
}

QWidget* DesktopShell::assistPage()
{
    auto* page = new QWidget;
    auto* layout = pageLayout(page, tr("开始协助"));
    auto* device = card(layout);
    auto* header = new QHBoxLayout;
    header->addWidget(label(tr("本设备"), "section"));
    header->addSpacing(10);
    header->addWidget(label(tr("允许他人远程协助")));
    shareButton_ = new ShareSwitch(tr("允许他人远程协助"));
    shareButton_->setObjectName(QStringLiteral("allowAssist"));
    header->addWidget(shareButton_);
    header->addStretch();
    device->addLayout(header);

    auto* local = new QHBoxLayout;
    local->setSpacing(14);
    auto* identification = new QVBoxLayout;
    identification->addStretch();
    identification->addWidget(label(tr("本设备ID"), "secondary"));
    deviceLabel_ = label(QStringLiteral("—"), "deviceId");
    deviceLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    identification->addWidget(deviceLabel_);
    local->addLayout(identification, 1);
    auto* access = new QGridLayout;
    access->setHorizontalSpacing(6);
    access->setVerticalSpacing(6);
    access->addWidget(label(tr("验证方式"), "secondary"), 0, 0);
    verification_ = new QComboBox;
    verification_->addItems({tr("临时验证码直连"), tr("验证码 + 本机确认")});
    verification_->setAccessibleName(tr("验证方式"));
    access->addWidget(verification_, 0, 1, 1, 3);
    access->addWidget(label(tr("验证码"), "secondary"), 1, 0);
    codeLabel_ = label(QStringLiteral("—"), "accessCode");
    codeLabel_->setMinimumWidth(72);
    access->addWidget(codeLabel_, 1, 1);
    showCode_ = iconButton(tr("显示验证码"), 0xe5f6);
    showCode_->setObjectName(QStringLiteral("showAccessCode"));
    showCode_->setCheckable(true);
    connect(showCode_, &QPushButton::toggled, this, [this](bool visible) {
        setIcon(showCode_, visible ? 0xe5f3 : 0xe5f6);
    });
    access->addWidget(showCode_, 1, 2);
    refreshCode_ = iconButton(tr("刷新验证码"), 0xf13e);
    refreshCode_->setObjectName(QStringLiteral("refreshAccessCode"));
    access->addWidget(refreshCode_, 1, 3);
    local->addLayout(access);
    copyCode_ = button(tr("复制并分享"));
    copyCode_->setObjectName(QStringLiteral("copyAccessCode"));
    copyCode_->setFixedWidth(112);
    local->addWidget(copyCode_, 0, Qt::AlignBottom);
    device->addLayout(local);

    auto* partner = card(layout);
    auto* partnerHeader = new QHBoxLayout;
    partnerHeader->addWidget(label(tr("远控伙伴设备"), "section"));
    partnerHeader->addStretch();
    auto* signIn = button(tr("前往登录"), "link");
    connect(signIn, &QPushButton::clicked, this, [this] { showPage(Account); });
    loginPrompt_ = new QWidget;
    loginPrompt_->setObjectName(QStringLiteral("partnerLoginHint"));
    auto* hintLayout = new QHBoxLayout(loginPrompt_);
    hintLayout->setContentsMargins(0, 0, 0, 0);
    hintLayout->addWidget(label(tr("请先登录后发起远程控制"), "secondary"));
    hintLayout->addWidget(signIn);
    partnerHeader->addWidget(loginPrompt_);
    partner->addLayout(partnerHeader);

    auto* inputs = new QGridLayout;
    inputs->setHorizontalSpacing(10);
    inputs->setVerticalSpacing(5);
    inputs->setColumnStretch(0, 115);
    inputs->setColumnStretch(1, 100);
    target_ = new QLineEdit;
    target_->setPlaceholderText(tr("请输入设备ID"));
    target_->setMaxLength(24);
    target_->setInputMethodHints(Qt::ImhDigitsOnly);
    code_ = new QLineEdit;
    code_->setPlaceholderText(tr("请输入远控代码"));
    code_->setMaxLength(128);
    code_->setEchoMode(QLineEdit::Password);
    code_->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    field(inputs, 0, tr("伙伴的设备ID"), target_);
    field(inputs, 1, tr("远控代码"), code_);
    connectButton_ = button(tr("连接"), "primary");
    connectButton_->setObjectName(QStringLiteral("connectDevice"));
    connectButton_->setFixedWidth(106);
    inputs->addWidget(connectButton_, 1, 2);
    partner->addLayout(inputs);
    viewOnly_ = new QCheckBox(tr("仅观看"));
    partner->addWidget(viewOnly_);

    auto* separator = new QFrame;
    separator->setObjectName(QStringLiteral("cardDivider"));
    separator->setFixedHeight(1);
    partner->addWidget(separator);
    auto* recentHeader = new QHBoxLayout;
    recentHeader->addWidget(label(tr("最近连接"), "section"), 1);
    clearRecent_ = button(tr("清除记录"), "link");
    clearRecent_->setFixedWidth(90);
    recentHeader->addWidget(clearRecent_);
    partner->addLayout(recentHeader);
    recent_ = new QListWidget;
    recent_->setFixedHeight(83);
    recent_->setViewMode(QListView::IconMode);
    recent_->setMovement(QListView::Static);
    recent_->setResizeMode(QListView::Adjust);
    recent_->setGridSize(QSize(178, 40));
    recent_->setWordWrap(false);
    recent_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recent_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    partner->addWidget(recent_);
    connect(recent_, &QListWidget::itemClicked, this, [this](const QListWidgetItem* item) {
        const auto id = item->data(Qt::UserRole).toString();
        if (id.isEmpty() || !target_->isEnabled()) return;
        target_->setText(displayId(id));
        code_->clear();
        code_->setFocus();
    });
    connect(clearRecent_, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("清除记录"), tr("清除最近连接记录？"),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        recent_->clear();
        storeHistory();
        readHistory();
    });
    layout->addStretch();
    return page;
}

QWidget* DesktopShell::accountPage()
{
    auto* page = new QWidget;
    auto* layout = pageLayout(page, tr("账户管理"));
    auto* profile = card(layout);
    profile->setAlignment(Qt::AlignTop);
    auto* mark = label({});
    mark->setPixmap(QIcon(QStringLiteral(":/osmium/logo.png")).pixmap(QSize(32, 32), devicePixelRatioF()));
    profile->addWidget(mark);
    profile->addWidget(label(tr("登录 Osmium"), "section"));
    accountState_ = note(tr("登录 Osmium 账户后，即可发起远程控制。"));
    accountState_->setFixedHeight(40);
    profile->addWidget(accountState_);
    auto* methods = new QHBoxLayout;
    methods->setSpacing(10);
    qrLoginButton_ = button(tr("扫码登录"), "primary");
    qrLoginButton_->setObjectName(QStringLiteral("qrLogin"));
    emailLoginButton_ = button(tr("邮箱登录"));
    emailLoginButton_->setObjectName(QStringLiteral("emailLogin"));
    oauthLoginButton_ = button(tr("第三方登录"));
    oauthLoginButton_->setObjectName(QStringLiteral("oauthLogin"));
    for (auto* method : {qrLoginButton_, emailLoginButton_, oauthLoginButton_})
        methods->addWidget(method, 1);
    profile->addLayout(methods);
    auto* separator = new QFrame;
    separator->setObjectName(QStringLiteral("cardDivider"));
    separator->setFixedHeight(1);
    profile->addWidget(separator);
    auto* form = new QGridLayout;
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(5);
    form->setColumnStretch(0, 1);
    loginKey_ = new QLineEdit;
    loginKey_->setMaxLength(256);
    loginKey_->setEchoMode(QLineEdit::Password);
    loginKey_->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    loginKey_->setPlaceholderText(tr("请输入登录密钥"));
    field(form, 0, tr("登录密钥"), loginKey_);
    loginButton_ = button(tr("使用密钥登录"));
    loginButton_->setFixedWidth(132);
    form->addWidget(loginButton_, 1, 1);
    profile->addLayout(form);
    layout->addStretch();
    return page;
}

QWidget* DesktopShell::settingsPage(const QUrl& endpoint)
{
    auto* page = new QWidget;
    auto* layout = pageLayout(page, tr("设置"));
    settingsTabs_ = new QTabWidget;
    settingsTabs_->setDocumentMode(true);
    settingsTabs_->tabBar()->setDrawBase(false);
    settingsTabs_->tabBar()->setElideMode(Qt::ElideNone);
    layout->addWidget(settingsTabs_, 1);

    auto tab = [this](const QString& title) {
        auto* contents = new QWidget;
        auto* panel = new QVBoxLayout(contents);
        panel->setContentsMargins(0, 15, 0, 0);
        settingsTabs_->addTab(contents, title);
        return panel;
    };

    auto* general = tab(tr("常规"));
    auto* account = card(general);
    account->addWidget(label(tr("账户"), "section"));
    auto* manage = button(tr("账户管理"));
    connect(manage, &QPushButton::clicked, this, [this] { showPage(Account); });
    account->addWidget(manage, 0, Qt::AlignLeft);
    general->addStretch();

    auto* security = tab(tr("采集与安全"));
    auto* sharing = card(security);
    sharing->addWidget(label(tr("被控权限"), "section"));
    allowInput_ = new QCheckBox(tr("允许对方使用键盘和鼠标"));
    sharing->addWidget(allowInput_);
    auto* screenRow = new QHBoxLayout;
    auto* screenLabel = label(tr("共享屏幕"));
    screen_ = new QComboBox;
    screen_->setMinimumWidth(172);
    screenLabel->setBuddy(screen_);
    screenRow->addWidget(screenLabel, 1);
    screenRow->addWidget(screen_);
    sharing->addLayout(screenRow);
    sharing->addWidget(note(tr("KDE 多屏环境下，启用键鼠时可在这里预选屏幕。仅观看时由系统授权窗口选屏。")));
    security->addStretch();

    auto* power = tab(tr("远程开关机"));
    card(power)->addWidget(note(tr("Linux 版暂未接入远程开关机。")));
    power->addStretch();

    auto* video = tab(tr("画面"));
    auto* videoCard = card(video);
    videoCard->addWidget(label(tr("远控画面"), "section"));
    auto* videoFields = new QGridLayout;
    videoFields->setHorizontalSpacing(10);
    resolution_ = new QComboBox;
    resolution_->addItem(QStringLiteral("1920 × 1080"), QSize(1920, 1080));
    resolution_->addItem(QStringLiteral("1280 × 720"), QSize(1280, 720));
    frameRate_ = new QComboBox;
    for (const int fps : {30, 60}) {
        frameRate_->addItem(QStringLiteral("%1 FPS").arg(fps), fps);
    }
    field(videoFields, 0, tr("分辨率"), resolution_);
    field(videoFields, 1, tr("帧率"), frameRate_);
    videoCard->addLayout(videoFields);
    videoCard->addWidget(note(tr("所选参数在下一次连接时请求，实际画面由被控端决定。")));
    video->addStretch();

    auto* audio = tab(tr("音频与输入"));
    auto* audioCard = card(audio);
    audioCard->addWidget(note(tr("当前支持键盘和鼠标。系统声音与手柄尚未接入。")));
    auto* inputSettings = button(tr("被控输入权限"));
    connect(inputSettings, &QPushButton::clicked, this, [this] { captureSettings(); });
    audioCard->addWidget(inputSettings, 0, Qt::AlignLeft);
    audio->addStretch();

    auto* network = tab(tr("网络"));
    auto* transport = card(network);
    transport->addWidget(label(tr("信令服务器"), "section"));
    transport->addWidget(label(endpoint.toDisplayString(), "secondary"));
    networkStatus_ = label({}, "secondary");
    transport->addWidget(networkStatus_);
    transport->addWidget(note(tr("局域网直连 · 加密传输")));
    network->addStretch();

    auto* devices = tab(tr("设备管理"));
    auto* local = card(devices);
    local->addWidget(label(tr("本设备"), "section"));
    auto* showLocal = button(tr("查看本机"));
    connect(showLocal, &QPushButton::clicked, this, [this] { showPage(Home); });
    local->addWidget(showLocal, 0, Qt::AlignLeft);
    devices->addStretch();

    auto* about = tab(tr("关于"));
    auto* info = card(about);
    info->addWidget(label(QStringLiteral("Osmium"), "brand"));
    info->addWidget(label(tr("Linux · %1").arg(QCoreApplication::applicationVersion()), "secondary"));
    about->addStretch();
    return page;
}

QWidget* DesktopShell::featurePage(const QString& title, const QString& availability, bool shortcut)
{
    auto* page = new QWidget;
    auto* layout = pageLayout(page, title);
    auto* section = card(layout);
    section->addWidget(note(availability));
    if (shortcut) {
        auto* assist = button(tr("开始远程协助"), "primary");
        connect(assist, &QPushButton::clicked, this, [this] { showPage(Assist); });
        section->addWidget(assist, 0, Qt::AlignLeft);
    }
    layout->addStretch();
    return page;
}

void DesktopShell::captureSettings()
{
    settingsTabs_->setCurrentIndex(1);
    showPage(Settings);
}

void DesktopShell::showPage(Page page)
{
    navigation_->button(page)->setChecked(true);
    pages_->setCurrentIndex(page);
}

void DesktopShell::postStatus(const QString& message)
{
    status_->setText(message);
}

void DesktopShell::setHomeStatus(const QString& device, bool online, bool controlled)
{
    setNavLabel(Home, device.isEmpty() ? tr("本机") : device);
    online_->setText(controlled ? tr("被控中") : online ? tr("在线") : tr("离线"));
    const QString state = controlled ? QStringLiteral("controlled") :
                          online ? QStringLiteral("online") : QStringLiteral("offline");
    if (online_->property("state") != state) {
        online_->setProperty("state", state);
        online_->style()->unpolish(online_);
        online_->style()->polish(online_);
    }
    name_->setText(device);
    name_->setToolTip(device);
    activeShare_->setText(controlled ? tr("本机被控中") : QString());
}

void DesktopShell::setAccountName(const QString& name)
{
    setNavLabel(Account, name.isEmpty() ? tr("账户管理") : name);
}

void DesktopShell::setNavLabel(Page page, const QString& text)
{
    auto* item = navigation_->button(page);
    item->setText(item->fontMetrics().elidedText(text, Qt::ElideRight, 145));
    item->setAccessibleName(text);
    item->setToolTip(text);
}

void DesktopShell::syncInputButton()
{
    inputButton_->setText(allowInput_->isChecked() ? tr("键鼠可控") : tr("观看模式"));
    inputButton_->setAccessibleName(inputButton_->text());
    inputButton_->setEnabled(allowInput_->isEnabled());
}

QString DesktopShell::displayId(const QString& id)
{
    if (id.size() != 9) return id;
    return id.left(3) + ' ' + id.mid(3, 3) + ' ' + id.right(3);
}

void DesktopShell::readHistory()
{
    const auto stored = QSettings().value(QStringLiteral("ui/recent")).toList();
    for (const auto& value : stored) {
        const auto device = value.toMap();
        const auto id = device.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) continue;
        const auto name = device.value(QStringLiteral("name")).toString();
        auto* item = new QListWidgetItem(name.isEmpty() || name == id ? displayId(id) :
                                         tr("%1  ·  %2").arg(name, displayId(id)), recent_);
        item->setData(Qt::UserRole, id);
        item->setData(Qt::UserRole + 1, name);
        item->setSizeHint(QSize(168, 36));
    }
    clearRecent_->setEnabled(recent_->count() > 0);
    if (recent_->count() == 0) {
        auto* empty = new QListWidgetItem(tr("暂无历史连接记录"), recent_);
        empty->setFlags(Qt::NoItemFlags);
        empty->setSizeHint(QSize(168, 36));
    }
}

void DesktopShell::storeHistory() const
{
    QVariantList list;
    for (int index = 0; index < recent_->count(); ++index) {
        const auto* item = recent_->item(index);
        const auto id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty()) {
            list.push_back(QVariantMap{{"id", id}, {"name", item->data(Qt::UserRole + 1)}});
        }
    }
    QSettings().setValue(QStringLiteral("ui/recent"), list);
}

void DesktopShell::addRecentDevice(const QString& id, const QString& name)
{
    for (int index = recent_->count() - 1; index >= 0; --index) {
        const auto previous = recent_->item(index)->data(Qt::UserRole).toString();
        if (previous.isEmpty() || previous == id) delete recent_->takeItem(index);
    }
    auto* item = new QListWidgetItem(name.isEmpty() || name == id ? displayId(id) :
                                     tr("%1  ·  %2").arg(name, displayId(id)));
    item->setData(Qt::UserRole, id);
    item->setData(Qt::UserRole + 1, name);
    item->setSizeHint(QSize(168, 36));
    recent_->insertItem(0, item);
    while (recent_->count() > 12) delete recent_->takeItem(12);
    clearRecent_->setEnabled(true);
    storeHistory();
}

void DesktopShell::applyTheme()
{
    const bool dark = darkTheme();
    if (dark_ == dark && !styleSheet().isEmpty()) return;
    dark_ = dark;
    QString sheet = QStringLiteral(R"(
        #osmiumShell, #sidebar { background: $SIDEBAR; }
        #content, #desktopPages, QScrollArea, QScrollArea > QWidget > QWidget, QTabWidget::pane {
            background: $PAGE;
        }
        #content { border-left: 1px solid $LINE; }
        QLabel, QCheckBox, QTabBar::tab, QPushButton, QComboBox, QLineEdit, QListWidget { color: $TEXT; }
        QLabel[role="secondary"], QLabel[role="navHeader"] { color: $MUTED; }
        QLabel[role="brand"], QLabel[role="section"] { font-size: 15px; font-weight: 600; }
        QLabel[role="navHeader"] { padding-left: 12px; font-size: 12px; }
        QLabel[role="title"] { font-size: 27px; font-weight: 600; }
        QLabel[role="deviceName"] { font-size: 22px; font-weight: 600; }
        QLabel[role="deviceId"] { font-size: 27px; font-weight: 600; }
        QLabel[role="accessCode"] { font-weight: 600; }
        QLabel[role="pill"] { color: $MUTED; background: $HOVER; border-radius: 13px; }
        QLabel[role="pill"][state="online"] { color: $SUCCESS; background: $SUCCESSBG; }
        QLabel[role="pill"][state="controlled"] { color: $DANGER; background: $DANGERBG; }
        QLabel[role="shareState"] { font-size: 26px; font-weight: 600; color: $TEXT; }
        #sessionStatus { color: $MUTED; border-top: 1px solid $LINE; background: $PAGE; }
        #cardDivider { background: $LINE; }
        QFrame[role="card"] { background: $CARD; border: 1px solid $LINE; border-radius: 10px; }
        #devicePreview {
            border-top-left-radius: 9px; border-top-right-radius: 9px; border-bottom: 1px solid $LINE;
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 $HERO1, stop:1 $HERO2);
        }
        QPushButton, QComboBox, QLineEdit {
            min-height: 34px; background: $CARD; border: 1px solid $LINE; border-radius: 6px;
        }
        QPushButton, QLineEdit { padding: 0 11px; }
        QComboBox { padding: 0 22px 0 9px; }
        QComboBox QAbstractItemView { color: $TEXT; background: $CARD; selection-background-color: $ACTIVE; }
        QLineEdit:focus, QComboBox:focus { border: 1px solid $ACCENT; }
        QPushButton[role="nav"] {
            min-height: 40px; max-height: 40px;
            padding: 0 11px; text-align: left; background: transparent;
            border: 1px solid transparent; border-left: 3px solid transparent; border-radius: 7px;
        }
        QPushButton[role="nav"]:checked, QPushButton[role="nav"]:checked:hover {
            border-left-color: $ACCENT; background: $ACTIVE; font-weight: 600;
        }
        QPushButton[role="icon"], QPushButton[role="dock"], QPushButton[role="link"] {
            min-height: 0; padding: 0 5px; background: transparent; border: 1px solid transparent;
        }
        QPushButton[role="icon"] { padding: 0; min-height: 30px; max-height: 30px; }
        QPushButton[role="dock"] { min-height: 46px; max-height: 46px; }
        QPushButton[role="icon"]::menu-indicator { image: none; }
        QPushButton[role="shortcut"] {
            background: transparent; border: 1px dashed $LINE; color: $ACCENT;
        }
        QPushButton[role="link"] { color: $ACCENT; }
        QPushButton:hover, QPushButton[role="nav"]:hover, QListWidget::item:hover { background: $HOVER; }
        QPushButton:pressed { background: $ACTIVE; }
        QPushButton[role="dock"]:hover, QPushButton[role="icon"]:hover, QPushButton[role="link"]:hover {
            background: $HOVER;
        }
        QPushButton[role="icon"]:checked { background: $ACTIVE; }
        QPushButton[role="primary"] { color: $ACCENTTEXT; background: $ACCENT; border-color: $ACCENT; }
        QPushButton[role="primary"]:hover { background: $ACCENTHOVER; border-color: $ACCENTHOVER; }
        QPushButton[role="primary"]:pressed { background: $ACCENTDOWN; border-color: $ACCENTDOWN; }
        QPushButton:focus { border-bottom-color: $ACCENT; }
        QPushButton:disabled, QPushButton[role="primary"]:disabled,
        QPushButton[role="link"]:disabled, QLineEdit:disabled, QComboBox:disabled, QCheckBox:disabled {
            color: $DISABLED;
        }
        QPushButton[role="primary"]:disabled { background: $HOVER; border-color: $LINE; }
        QMenu { background: $CARD; color: $TEXT; border: 1px solid $LINE; padding: 5px; }
        QMenu::item { padding: 6px 16px; }
        QMenu::item:selected { background: $ACTIVE; }
        QTabWidget::pane { border: none; }
        QTabBar::tab {
            background: transparent; padding: 8px 10px; border-bottom: 2px solid transparent;
        }
        QTabBar::tab:selected { color: $ACCENT; border-bottom-color: $ACCENT; }
        QTabBar::tab:hover { background: $HOVER; }
        QScrollBar:vertical { width: 11px; background: transparent; margin: 0; }
        QScrollBar::handle:vertical { background: $LINE; min-height: 26px; margin: 2px; border-radius: 3px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
        QListWidget { border: none; background: $CARD; }
        QListWidget::item { padding: 2px 8px; border-radius: 5px; }
        QListWidget::item:enabled { background: $PAGE; }
        QListWidget::item:disabled { color: $MUTED; }
        QListWidget::item:selected { color: $TEXT; background: $ACTIVE; }
    )");
    const std::array colors{
        std::array{"$ACCENTHOVER", "#1676ca", "#82d8ff"}, std::array{"$ACCENTDOWN", "#005397", "#37b5ec"},
        std::array{"$ACCENTTEXT", "#ffffff", "#11293a"}, std::array{"$ACCENT", "#0067c0", "#60cdff"},
        std::array{"$SIDEBAR", "#edf1f6", "#232833"}, std::array{"$PAGE", "#f7f9fc", "#1e222a"},
        std::array{"$CARD", "#ffffff", "#292f3b"}, std::array{"$LINE", "#dce3ed", "#414b59"},
        std::array{"$TEXT", "#1a2636", "#e7edf5"}, std::array{"$MUTED", "#56667a", "#acb9c8"},
        std::array{"$DISABLED", "#798699", "#838f9e"}, std::array{"$HOVER", "#eaf0f8", "#353f4d"},
        std::array{"$ACTIVE", "#ddeafa", "#273e54"}, std::array{"$HERO1", "#b8d7f4", "#2c506b"},
        std::array{"$HERO2", "#edf4fd", "#263646"}, std::array{"$SUCCESSBG", "#e5f5e9", "#263e33"},
        std::array{"$SUCCESS", "#26733a", "#8cdbac"}, std::array{"$DANGERBG", "#fdecea", "#512e2d"},
        std::array{"$DANGER", "#ab2d26", "#ffad9f"},
    };
    for (const auto& entry : colors) sheet.replace(QLatin1StringView(entry[0]), QLatin1StringView(entry[dark ? 2 : 1]));
    setStyleSheet(sheet);
    for (auto* item : findChildren<QPushButton*>()) {
        if (item->property("glyph").isValid()) setIcon(item, item->property("glyph").value<ushort>());
    }
}
