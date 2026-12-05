#include "mainwindow.h"

#include "busconfigdialog.h"
#include "canviewpage.h"
#include "cyphalpublishwidget.h"
#include "devicemanagerdialog.h"
#include "periodicsendwidget.h"
#include "pluginmanager.h"
#include "pluginpage.h"
#include "protocolconfigdialog.h"
#include "recordwidget.h"
#include "sendwidget.h"
#include "seriallogwidget.h"
#include "virtualdevice.h"
#ifdef HAVE_SERIALPORT
#include "slcandevice.h"
#include "u2cdevice.h"
#endif
#ifdef HAVE_WINUSB
#include "otadialog.h"
#include "u2c2device.h"
#endif

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTextStream>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#ifdef HAVE_SERIALPORT
#include <QSerialPortInfo>
#endif

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbt.h>
#endif

// 把主窗口的一个通道包装成插件用的 CanViewBus：
// 插件的 send() 走正常的发送路径（会记进录制、显示在 CAN 视图里），
// 收帧由 onFramesReceived 转给插件。
class MainWindow::BusAdapter : public CanViewBus
{
public:
    BusAdapter(MainWindow *window, int channel)
        : m_window(window)
        , m_channel(channel)
    {
    }

    QString name() const override
    {
        const Channel *ch = m_window->channelById(m_channel);
        if (!ch)
            return QStringLiteral("通道 %1").arg(m_channel);
        const CanDevice::Config cfg = ch->running ? ch->dev->config() : ch->cfg;
        return QStringLiteral("%1  %2kbps%3")
            .arg(m_window->channelLabel(ch))
            .arg(cfg.bitrate / 1000)
            .arg(cfg.fd ? QStringLiteral(" FD") : QString());
    }

    bool isRunning() const override
    {
        const Channel *ch = m_window->channelById(m_channel);
        return ch && ch->running;
    }

    bool send(const CanFrame &frame) override
    {
        CanFrame f = frame;
        f.channel = m_channel;
        bool accepted = false;
        m_window->onSendFrame(f, &accepted);
        return accepted;
    }

    void setFrameHandler(std::function<void(const CanFrame &)> handler) override
    {
        m_handler = std::move(handler);
    }

    quint64 nowUs() const override
    {
        const Channel *ch = m_window->channelById(m_channel);
        return ch && ch->dev ? ch->dev->nowUs() : 0;
    }

    void deliver(const CanFrame &frame)
    {
        if (m_handler)
            m_handler(frame);
    }

private:
    MainWindow *m_window;
    int m_channel;
    std::function<void(const CanFrame &)> m_handler;
};

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("CAN View - USB2CAN 上位机"));
    resize(1280, 800);

    // 中间：视图页。前两页（全部通道）常驻，通道自己的视图可以关闭
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_allView = new CanViewPage(-1);
    m_allLog = new SerialLogWidget(true);
    m_tabs->addTab(m_allView, QStringLiteral("CAN视图（全部）"));
    m_tabs->addTab(m_allLog, QStringLiteral("驱动报文（全部）"));
    for (int i = 0; i < 2; ++i)
        m_tabs->tabBar()->setTabButton(i, QTabBar::RightSide, nullptr);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::onTabCloseRequested);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updateStats);
    setCentralWidget(m_tabs);

    createActions();
    createMenus();
    createToolBar();
    createDocks();
    createStatusBar();

    ProtocolConfig protocol;
    protocol.load();
    setProtocolConfig(protocol);
    if (!PluginManager::instance().errors().isEmpty())
        showMessage(QStringLiteral("%1 个协议插件加载失败，见“插件”菜单")
                        .arg(PluginManager::instance().errors().size()), 10000);

    m_refreshTimer.setInterval(50);
    connect(&m_refreshTimer, &QTimer::timeout, this, &MainWindow::flushPending);
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] {
        m_allLog->flush();
        for (SerialLogWidget *log : std::as_const(m_chLogs))
            log->flush();
    });
    m_refreshTimer.start();

    m_statsTimer.setInterval(1000);
    connect(&m_statsTimer, &QTimer::timeout, this, [this] {
        m_lblRate->setText(QStringLiteral("接收速率: %1 帧/秒").arg(m_rxCount - m_rxAtLastStat));
        m_rxAtLastStat = m_rxCount;
        updateStats();
    });
    m_statsTimer.start();

    // USB 插拔：事件去抖后统一检查
    m_hotplugTimer.setSingleShot(true);
    m_hotplugTimer.setInterval(600);
    connect(&m_hotplugTimer, &QTimer::timeout, this, &MainWindow::onHotplug);
    // 有通道断开时每秒检查一次是否插回（插拔通知之外的兜底，也覆盖读错误但设备仍在的情况）
    m_reconnectTimer.setInterval(1000);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &MainWindow::tryReconnect);
    registerHotplug();

    updateDeviceTree();
    updateActions();
    updateStats();

    // 插件可能需要访问总线（CANopen 维护/升级）：主窗口就绪后再把 CanViewHost 交给它们
    PluginManager::instance().setHost(this);
}

QVector<CanViewBus *> MainWindow::buses() const
{
    QVector<CanViewBus *> list;
    for (Channel *ch : m_channels) {
        if (!ch->running)
            continue;
        BusAdapter *&adapter = m_busAdapters[ch->id];
        if (!adapter)
            adapter = new BusAdapter(const_cast<MainWindow *>(this), ch->id);
        list.append(adapter);
    }
    return list;
}

QWidget *MainWindow::dialogParent()
{
    return this;
}

void MainWindow::setBusy(bool busy, const QString &text)
{
    if (m_busy == busy) {
        if (busy && !text.isEmpty())
            showMessage(text, 0);
        return;
    }
    m_busy = busy;

    // 锁住“其它操作”：设备、发送、录制、切页、菜单/工具栏；
    // 中间的报文表格保持可用（可以滚动、看报文），刷新也不停。
    if (auto *toolbar = findChild<QToolBar *>(QStringLiteral("mainToolBar")))
        toolbar->setEnabled(!busy);
    menuBar()->setEnabled(!busy);
    m_deviceTree->setEnabled(!busy);
    if (auto *dock = findChild<QDockWidget *>(QStringLiteral("sendDock")))
        dock->setEnabled(!busy);
    if (auto *dock = findChild<QDockWidget *>(QStringLiteral("recordDock")))
        dock->setEnabled(!busy);
    m_tabs->tabBar()->setEnabled(!busy);

    if (busy) {
        showMessage(text.isEmpty() ? QStringLiteral("忙…") : text, 0);
        QApplication::setOverrideCursor(Qt::BusyCursor);
    } else {
        showMessage(QStringLiteral("就绪"), 3000);
        QApplication::restoreOverrideCursor();
        updateActions();
    }
}

bool MainWindow::openPluginPage(const QString &pluginId)
{
    openPluginDock(pluginId);
    return true;
}

void MainWindow::openPluginDock(const QString &pluginId)
{
    if (QDockWidget *existing = m_pluginDocks.value(pluginId)) {
        existing->show();
        existing->raise();
        return;
    }

    const PluginManager::Entry *entry = PluginManager::instance().find(pluginId);
    if (!entry || !entry->iface || !entry->hasConfigPage) {
        QMessageBox::information(this, QStringLiteral("插件"),
                                 QStringLiteral("插件“%1”没有维护页。").arg(pluginId));
        return;
    }
    QWidget *page = entry->iface->createConfigPage(this);
    if (!page) {
        QMessageBox::information(this, QStringLiteral("插件"),
                                 QStringLiteral("插件“%1”的维护页没有创建出来。").arg(entry->name));
        return;
    }

    auto *dock = new QDockWidget(entry->name, this);
    dock->setObjectName(QStringLiteral("pluginDock_") + pluginId);
    dock->setWidget(page);
    dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    if (auto *send = findChild<QDockWidget *>(QStringLiteral("sendDock")))
        tabifyDockWidget(send, dock);
    m_pluginDocks.insert(pluginId, dock);
    connect(dock, &QObject::destroyed, this, [this, pluginId] { m_pluginDocks.remove(pluginId); });
    dock->show();
    dock->raise();
    resizeDocks({dock}, {420}, Qt::Vertical);

    for (QAction *a : menuBar()->actions()) {
        if (a->menu() && a->text().startsWith(QStringLiteral("视图"))) {
            a->menu()->addSeparator();
            a->menu()->addAction(dock->toggleViewAction());
            break;
        }
    }
    showMessage(QStringLiteral("已打开 %1 维护页（窗口底部）").arg(entry->name), 5000);
}

MainWindow::~MainWindow()
{
#ifdef Q_OS_WIN
    if (m_devNotify)
        UnregisterDeviceNotification(m_devNotify);
#endif
    while (!m_channels.isEmpty())
        closeChannel(m_channels.first());
    qDeleteAll(m_busAdapters);
    m_busAdapters.clear();
}

// ---- USB 插拔

void MainWindow::registerHotplug()
{
#ifdef Q_OS_WIN
    // 所有设备接口类的到达 / 移除都通知本窗口（WinUSB 设备接口、COM 口都在内）
    DEV_BROADCAST_DEVICEINTERFACE_W filter = {};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    m_devNotify = RegisterDeviceNotificationW(reinterpret_cast<HWND>(winId()), &filter,
                                              DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
#endif
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    const MSG *msg = static_cast<const MSG *>(message);
    if (msg->message == WM_DEVICECHANGE
        && (msg->wParam == DBT_DEVICEARRIVAL || msg->wParam == DBT_DEVICEREMOVECOMPLETE))
        m_hotplugTimer.start();   // 一次插拔会连续来好几个接口的通知
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // 插件在跑 OTA/连续下发时，整个窗口不能关（槽函数还在执行）
    if (m_busy) {
        event->ignore();
        showMessage(QStringLiteral("正在执行操作，完成后才能关闭（报文仍会显示）"), 5000);
        return;
    }
    QMainWindow::closeEvent(event);
}

// 通道的硬件是否在系统里
bool MainWindow::devicePresent(const Channel *ch) const
{
    switch (ch->type) {
    case DeviceManagerDialog::Virtual:
        return true;
    case DeviceManagerDialog::Slcan:
    case DeviceManagerDialog::U2c:
#ifdef HAVE_SERIALPORT
        for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts())
            if (info.portName().compare(ch->cfg.port, Qt::CaseInsensitive) == 0)
                return true;
#endif
        return false;
    case DeviceManagerDialog::U2c2:
#ifdef HAVE_WINUSB
        for (const auto &dev : U2c2Device::availableDevices())
            if (ch->cfg.port.isEmpty() || dev.first.compare(ch->cfg.port, Qt::CaseInsensitive) == 0)
                return true;
#endif
        return false;
    }
    return false;
}

void MainWindow::onHotplug()
{
    emit usbDevicesChanged();
    // 串口的错误通知有时要等下一次读写才来：这里主动检查，拔出后立即停止
    bool anyLost = false;
    for (Channel *ch : std::as_const(m_channels)) {
        if (ch->running && !devicePresent(ch))
            onDeviceLost(ch, QStringLiteral("设备已拔出"));
        anyLost = anyLost || ch->lost;
    }
    if (anyLost)
        tryReconnect();
}

void MainWindow::onDeviceLost(Channel *ch, const QString &reason)
{
    if (!ch->running)
        return;
    ch->dev->close();
    ch->running = false;
    ch->hasBus = false;
    ch->lost = true;
    ch->reconnectFailures = 0;
    flushPending();
    m_reconnectTimer.start();
    showMessage(QStringLiteral("%1 已停止：%2。插回后自动重新连接").arg(channelLabel(ch), reason), 0);
    refreshTargets();
    updateDeviceTree();
    updateActions();
}

void MainWindow::tryReconnect()
{
    bool waiting = false;
    for (Channel *ch : std::as_const(m_channels)) {
        if (!ch->lost || ch->running)
            continue;
        if (!devicePresent(ch)) {
            waiting = true;
            continue;
        }
        // 刚枚举出来的设备可能还没准备好（固件启动、驱动加载），失败了下一秒再试
        startChannel(ch);
        if (ch->running) {
            showMessage(QStringLiteral("%1 已重新连接并恢复").arg(channelLabel(ch)), 8000);
        } else if (++ch->reconnectFailures >= 10) {
            ch->lost = false;
            showMessage(QStringLiteral("%1 已插回，但 10 次自动重连都失败了，请检查设备后手动启动").arg(channelLabel(ch)), 0);
            updateDeviceTree();
        } else {
            waiting = true;
        }
    }
    if (!waiting)
        m_reconnectTimer.stop();
}

// ---- 界面

void MainWindow::createActions()
{
    QStyle *s = style();

    m_actDevice = new QAction(s->standardIcon(QStyle::SP_ComputerIcon), QStringLiteral("添加设备"), this);
    m_actDevice->setShortcut(QKeySequence(QStringLiteral("Ctrl+D")));
    m_actDevice->setToolTip(QStringLiteral("添加一个设备，作为新的通道（可以同时打开多个设备）"));
    connect(m_actDevice, &QAction::triggered, this, &MainWindow::addDevice);

    m_actEdit = new QAction(s->standardIcon(QStyle::SP_FileDialogDetailedView), QStringLiteral("设备设置"), this);
    m_actEdit->setToolTip(QStringLiteral("修改所选通道的设备和参数（也可以双击设备列表）"));
    connect(m_actEdit, &QAction::triggered, this, [this] { editDevice(selectedChannel()); });

    m_actOpenView = new QAction(s->standardIcon(QStyle::SP_FileDialogListView), QStringLiteral("打开 CAN 视图"), this);
    m_actOpenView->setToolTip(QStringLiteral("为所选通道新开一页，只显示它的 CAN 帧（也可以双击设备列表）"));
    connect(m_actOpenView, &QAction::triggered, this, [this] { openChannelView(selectedChannel()); });

    m_actOpenLog = new QAction(s->standardIcon(QStyle::SP_FileIcon), QStringLiteral("打开驱动报文"), this);
    m_actOpenLog->setToolTip(QStringLiteral("为所选通道新开一页，显示驱动与设备之间收发的原始数据"));
    connect(m_actOpenLog, &QAction::triggered, this, [this] { openChannelLog(selectedChannel()); });

    m_actStart = new QAction(s->standardIcon(QStyle::SP_MediaPlay), QStringLiteral("启动"), this);
    m_actStart->setShortcut(QKeySequence(QStringLiteral("F5")));
    m_actStart->setToolTip(QStringLiteral("启动所选通道 (F5)"));
    connect(m_actStart, &QAction::triggered, this, [this] { startChannel(selectedChannel()); });

    m_actStop = new QAction(s->standardIcon(QStyle::SP_MediaStop), QStringLiteral("停止"), this);
    m_actStop->setShortcut(QKeySequence(QStringLiteral("F6")));
    m_actStop->setToolTip(QStringLiteral("停止所选通道 (F6)"));
    connect(m_actStop, &QAction::triggered, this, [this] { stopChannel(selectedChannel()); });

    m_actStartAll = new QAction(s->standardIcon(QStyle::SP_MediaSeekForward), QStringLiteral("全部启动"), this);
    m_actStartAll->setShortcut(QKeySequence(QStringLiteral("Shift+F5")));
    connect(m_actStartAll, &QAction::triggered, this, &MainWindow::startAll);

    m_actStopAll = new QAction(s->standardIcon(QStyle::SP_MediaSkipBackward), QStringLiteral("全部停止"), this);
    m_actStopAll->setShortcut(QKeySequence(QStringLiteral("Shift+F6")));
    connect(m_actStopAll, &QAction::triggered, this, &MainWindow::stopAll);

    m_actClose = new QAction(s->standardIcon(QStyle::SP_DialogCloseButton), QStringLiteral("关闭设备"), this);
    m_actClose->setToolTip(QStringLiteral("关闭所选通道的设备并从列表移除"));
    connect(m_actClose, &QAction::triggered, this, [this] { closeChannel(selectedChannel()); });

    m_actClear = new QAction(s->standardIcon(QStyle::SP_DialogResetButton), QStringLiteral("清空"), this);
    m_actClear->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
    connect(m_actClear, &QAction::triggered, this, &MainWindow::clearView);

    m_actPause = new QAction(s->standardIcon(QStyle::SP_MediaPause), QStringLiteral("暂停显示"), this);
    m_actPause->setCheckable(true);
    m_actPause->setShortcut(QKeySequence(QStringLiteral("Space")));

    m_actScroll = new QAction(s->standardIcon(QStyle::SP_ArrowDown), QStringLiteral("自动滚动"), this);
    m_actScroll->setCheckable(true);
    m_actScroll->setChecked(true);

    m_actMerge = new QAction(s->standardIcon(QStyle::SP_FileDialogListView), QStringLiteral("合并相同ID"), this);
    m_actMerge->setCheckable(true);
    connect(m_actMerge, &QAction::toggled, this, [this](bool on) {
        m_pending.clear();
        for (CanViewPage *p : pages())
            p->setMergeMode(on);
        showMessage(on ? QStringLiteral("已切换到合并显示") : QStringLiteral("已切换到实时显示"));
    });

    m_actProtocol = new QAction(s->standardIcon(QStyle::SP_FileDialogContentsView), QStringLiteral("协议配置"), this);
    connect(m_actProtocol, &QAction::triggered, this, &MainWindow::openProtocolConfig);

    m_actBusConfig = new QAction(s->standardIcon(QStyle::SP_DriveNetIcon), QStringLiteral("总线配置"), this);
    m_actBusConfig->setToolTip(QStringLiteral("RS485 / EtherCAT 总线配置"));
    connect(m_actBusConfig, &QAction::triggered, this, [this] {
        BusConfigDialog dlg(this);
        if (dlg.exec() == QDialog::Accepted)
            showMessage(QStringLiteral("总线配置已保存"));
    });

    m_actRecord = new QAction(s->standardIcon(QStyle::SP_DialogNoButton), QStringLiteral("录制"), this);
    m_actRecord->setCheckable(true);
    m_actRecord->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    m_actRecord->setToolTip(QStringLiteral("把所有通道收发的帧录进 .canrec 文件，之后可以回放 (Ctrl+R)"));
    connect(m_actRecord, &QAction::triggered, this, [this] {
        m_recordWidget->toggleRecording();
        m_actRecord->setChecked(m_recordWidget->isRecording());   // 开始失败时恢复
    });

    m_actSave = new QAction(s->standardIcon(QStyle::SP_DialogSaveButton), QStringLiteral("保存数据"), this);
    m_actSave->setShortcut(QKeySequence::Save);
    connect(m_actSave, &QAction::triggered, this, &MainWindow::saveData);
}

void MainWindow::createMenus()
{
    QMenu *dev = menuBar()->addMenu(QStringLiteral("设备(&D)"));
    dev->addAction(m_actDevice);
    dev->addAction(m_actEdit);
    dev->addAction(m_actOpenView);
    dev->addAction(m_actOpenLog);
    dev->addSeparator();
    dev->addAction(m_actStart);
    dev->addAction(m_actStop);
    dev->addAction(m_actStartAll);
    dev->addAction(m_actStopAll);
    dev->addAction(m_actClose);
    dev->addSeparator();
    dev->addAction(m_actBusConfig);
#ifdef HAVE_WINUSB
    dev->addSeparator();
    dev->addAction(style()->standardIcon(QStyle::SP_BrowserReload), QStringLiteral("固件升级 (OTA)…"), this,
                   &MainWindow::openOtaDialog);
#endif
    dev->addSeparator();
    dev->addAction(QStringLiteral("退出"), this, &QWidget::close);

    QMenu *view = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    view->addAction(m_actClear);
    view->addAction(m_actPause);
    view->addAction(m_actScroll);
    view->addAction(m_actMerge);
    view->addSeparator();
    view->addAction(m_actRecord);
    view->addAction(m_actSave);
    view->addAction(m_actProtocol);

    m_pluginMenu = menuBar()->addMenu(QStringLiteral("插件(&P)"));
    refreshPluginMenu();

    QMenu *help = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
    help->addAction(QStringLiteral("关于"), this, [this] {
        QMessageBox::about(this, QStringLiteral("关于 CAN View"),
                           QStringLiteral("<b>CAN View</b> 1.0<br>USB2CAN 上位机：基础功能是报文显示，"
                                          "协议解析（CANopen、Cyphal、DroneCAN、J1939 等）由插件提供<br><br>"
                                          "已加载 %1 个协议插件，插件目录：<br>%2<br><br>"
                                          "支持设备：虚拟设备、SLCAN 串口、U2C v1 / v2 USB2CAN，可同时打开多个<br>"
                                          "基于 Qt %3")
                               .arg(PluginManager::instance().entries().size())
                               .arg(PluginManager::searchDirs().join(QStringLiteral("<br>")))
                               .arg(QString::fromLatin1(qVersion())));
    });
}

void MainWindow::createToolBar()
{
    QToolBar *tb = addToolBar(QStringLiteral("工具栏"));
    tb->setObjectName(QStringLiteral("mainToolBar"));
    tb->setMovable(false);
    tb->setIconSize(QSize(24, 24));
    tb->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    tb->addAction(m_actDevice);
    tb->addSeparator();
    tb->addAction(m_actStart);
    tb->addAction(m_actStop);
    tb->addAction(m_actStartAll);
    tb->addAction(m_actStopAll);
    tb->addSeparator();
    tb->addAction(m_actClear);
    tb->addAction(m_actPause);
    tb->addAction(m_actScroll);
    tb->addAction(m_actMerge);
    tb->addAction(m_actRecord);
    tb->addAction(m_actSave);
    tb->addAction(m_actProtocol);
    tb->addAction(m_actBusConfig);
    tb->addSeparator();

    auto *filterBox = new QWidget;
    auto *fl = new QHBoxLayout(filterBox);
    fl->setContentsMargins(8, 0, 8, 0);
    fl->addWidget(new QLabel(QStringLiteral("ID过滤:")));
    m_filterEdit = new QLineEdit;
    m_filterEdit->setPlaceholderText(QStringLiteral("如 123, 200-2FF"));
    m_filterEdit->setClearButtonEnabled(true);
    m_filterEdit->setFixedWidth(180);
    fl->addWidget(m_filterEdit);
    fl->addSpacing(8);
    fl->addWidget(new QLabel(QStringLiteral("方向:")));
    m_dirFilter = new QComboBox;
    m_dirFilter->addItems({QStringLiteral("全部"), QStringLiteral("接收"), QStringLiteral("发送")});
    fl->addWidget(m_dirFilter);
    fl->addSpacing(8);
    fl->addWidget(new QLabel(QStringLiteral("协议:")));
    m_protocolCombo = new QComboBox;
    m_protocolCombo->setMinimumWidth(190);
    refreshProtocolCombo();
    fl->addWidget(m_protocolCombo);
    filterBox->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    tb->addWidget(filterBox);

    connect(m_filterEdit, &QLineEdit::editingFinished, this, &MainWindow::applyFilter);
    connect(m_filterEdit, &QLineEdit::textChanged, this, [this](const QString &t) {
        if (t.isEmpty())
            applyFilter();
    });
    connect(m_dirFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::applyFilter);
    connect(m_protocolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        ProtocolConfig cfg = m_protocol;
        cfg.protocol = m_protocolCombo->currentData().toString();
        setProtocolConfig(cfg);
    });
}

void MainWindow::createDocks()
{
    // 左侧：设备列表（每个设备一个通道）
    m_deviceTree = new QTreeWidget;
    m_deviceTree->setHeaderLabels({QStringLiteral("设备"), QStringLiteral("状态")});
    m_deviceTree->setRootIsDecorated(true);
    // 第一列按内容撑开，放不下时出现横向滚动条，不截断文字
    m_deviceTree->header()->setStretchLastSection(true);
    m_deviceTree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_deviceTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_deviceTree, &QTreeWidget::itemSelectionChanged, this, &MainWindow::updateActions);
    connect(m_deviceTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        if (!item->parent())   // 双击设备行：打开这个通道的 CAN 视图
            openChannelView(selectedChannel());
    });
    connect(m_deviceTree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        if (m_deviceTree->itemAt(pos) && selectedChannel()) {
            menu.addAction(m_actOpenView);
            menu.addAction(m_actOpenLog);
            menu.addSeparator();
            menu.addAction(m_actStart);
            menu.addAction(m_actStop);
            menu.addAction(m_actEdit);
            menu.addAction(m_actClose);
            menu.addSeparator();
        }
        menu.addAction(m_actDevice);
        menu.exec(m_deviceTree->viewport()->mapToGlobal(pos));
    });

    auto *devDock = new QDockWidget(QStringLiteral("设备列表"), this);
    devDock->setObjectName(QStringLiteral("deviceDock"));
    devDock->setWidget(m_deviceTree);
    devDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::LeftDockWidgetArea, devDock);
    resizeDocks({devDock}, {260}, Qt::Horizontal);

    // 底部：发送
    m_sendWidget = new SendWidget;
    connect(m_sendWidget, &SendWidget::frameReady, this, &MainWindow::onSendFrame);
    connect(m_sendWidget, &SendWidget::message, this, [this](const QString &t) { showMessage(t); });

    m_cyphalWidget = new CyphalPublishWidget;
    connect(m_cyphalWidget, &CyphalPublishWidget::frameReady, this, &MainWindow::onSendFrame);
    connect(m_cyphalWidget, &CyphalPublishWidget::message, this, [this](const QString &t) { showMessage(t, 8000); });

    m_periodicWidget = new PeriodicSendWidget;
    connect(m_periodicWidget, &PeriodicSendWidget::frameReady, this, &MainWindow::onSendFrame);
    connect(m_periodicWidget, &PeriodicSendWidget::message, this, [this](const QString &t) { showMessage(t); });

    auto *sendTabs = new QTabWidget;
    sendTabs->addTab(m_sendWidget, QStringLiteral("普通发送"));
    sendTabs->addTab(m_periodicWidget, QStringLiteral("定时发送"));
    sendTabs->addTab(m_cyphalWidget, QStringLiteral("Cyphal 发布"));

    auto *sendDock = new QDockWidget(QStringLiteral("发送"), this);
    sendDock->setObjectName(QStringLiteral("sendDock"));
    sendDock->setWidget(sendTabs);
    sendDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::BottomDockWidgetArea, sendDock);

    // 底部另一页：录制 / 回放
    m_recordWidget = new RecordWidget;
    connect(m_recordWidget, &RecordWidget::message, this, [this](const QString &t) { showMessage(t, 8000); });
    connect(m_recordWidget, &RecordWidget::recordingChanged, this, [this](bool on) {
        m_actRecord->setChecked(on);
        m_actRecord->setText(on ? QStringLiteral("录制中") : QStringLiteral("录制"));
    });
    connect(m_recordWidget, &RecordWidget::playbackFrames, this, &MainWindow::onPlaybackFrames);
    auto *recordDock = new QDockWidget(QStringLiteral("录制 / 回放"), this);
    recordDock->setObjectName(QStringLiteral("recordDock"));
    recordDock->setWidget(m_recordWidget);
    recordDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::BottomDockWidgetArea, recordDock);
    tabifyDockWidget(sendDock, recordDock);
    sendDock->raise();
    connect(m_actRecord, &QAction::triggered, recordDock, &QDockWidget::raise);

    QMenu *viewMenu = nullptr;
    for (QAction *a : menuBar()->actions())
        if (a->menu() && a->text().startsWith(QStringLiteral("视图")))
            viewMenu = a->menu();
    if (viewMenu) {
        viewMenu->addSeparator();
        viewMenu->addAction(devDock->toggleViewAction());
        viewMenu->addAction(sendDock->toggleViewAction());
        viewMenu->addAction(recordDock->toggleViewAction());
    }
}

void MainWindow::createStatusBar()
{
    auto make = [this](int minWidth) {
        auto *l = new QLabel;
        l->setMinimumWidth(minWidth);
        statusBar()->addPermanentWidget(l);
        return l;
    };
    m_lblDevice = make(220);
    m_lblRx = make(120);
    m_lblTx = make(120);
    m_lblRate = make(130);
    m_lblRows = make(120);
}

void MainWindow::showMessage(const QString &text, int timeoutMs)
{
    statusBar()->showMessage(text, timeoutMs);
}

// ---- 设备 / 通道

MainWindow::Channel *MainWindow::channelById(int id) const
{
    for (Channel *ch : m_channels)
        if (ch->id == id)
            return ch;
    return nullptr;
}

MainWindow::Channel *MainWindow::selectedChannel() const
{
    const QList<QTreeWidgetItem *> sel = m_deviceTree->selectedItems();
    if (!sel.isEmpty())
        return channelById(sel.first()->data(0, Qt::UserRole).toInt());
    return m_channels.size() == 1 ? m_channels.first() : nullptr;   // 只有一个设备时不用先选
}

QString MainWindow::channelLabel(const Channel *ch) const
{
    return QStringLiteral("通道 %1（%2）").arg(ch->id).arg(ch->dev->name());
}

CanDevice *MainWindow::createDevice(DeviceManagerDialog::DeviceType type)
{
    switch (type) {
    case DeviceManagerDialog::Virtual:
        return new VirtualDevice(this);
    case DeviceManagerDialog::Slcan:
#ifdef HAVE_SERIALPORT
        return new SlcanDevice(this);
#else
        return nullptr;
#endif
    case DeviceManagerDialog::U2c:
#ifdef HAVE_SERIALPORT
        return new U2cDevice(this);
#else
        return nullptr;
#endif
    case DeviceManagerDialog::U2c2:
#ifdef HAVE_WINUSB
        return new U2c2Device(this);
#else
        return nullptr;
#endif
    }
    return nullptr;
}

void MainWindow::attachDevice(Channel *ch, CanDevice *dev)
{
    ch->dev = dev;
    connect(dev, &CanDevice::errorOccurred, this, [this, ch](const QString &msg) {
        showMessage(QStringLiteral("通道 %1：%2").arg(ch->id).arg(msg), 8000);
    });
    connect(dev, &CanDevice::deviceLost, this, [this, ch](const QString &reason) { onDeviceLost(ch, reason); });
    connect(dev, &CanDevice::framesReceived, this, [this, ch](const QVector<CanFrame> &frames) {
        onFramesReceived(ch->id, frames);
    });
    connect(dev, &CanDevice::rawTraffic, this, [this, ch](bool tx, const QByteArray &data) {
        m_allLog->appendFrom(ch->id, tx, data);
        if (SerialLogWidget *log = m_chLogs.value(ch->id))
            log->append(tx, data);
    });
    connect(dev, &CanDevice::busStatusChanged, this, [this, ch](const CanBusStatus &s) {
        const bool changed = s.state != ch->bus.state || s.tec != ch->bus.tec || s.rec != ch->bus.rec
                             || s.rxOverruns != ch->bus.rxOverruns || s.txDropped != ch->bus.txDropped
                             || s.busErrors != ch->bus.busErrors;
        ch->bus = s;
        ch->hasBus = true;
        if (changed)
            updateDeviceTree();
    });
}

// 同一个硬件（同一个串口 / 同一个 USB 设备）已被别的通道使用
MainWindow::Channel *MainWindow::usedBy(DeviceManagerDialog::DeviceType type, const QString &port, const Channel *except) const
{
    if (type == DeviceManagerDialog::Virtual)
        return nullptr;
    const bool serial = type == DeviceManagerDialog::Slcan || type == DeviceManagerDialog::U2c;
    for (Channel *ch : m_channels) {
        if (ch == except || ch->type == DeviceManagerDialog::Virtual)
            continue;
        const bool chSerial = ch->type == DeviceManagerDialog::Slcan || ch->type == DeviceManagerDialog::U2c;
        if (serial != chSerial)
            continue;
        // U2C v2 端口为空表示“第一个设备”，与任何 U2C v2 通道都可能冲突
        if (port.isEmpty() || ch->cfg.port.isEmpty() || port.compare(ch->cfg.port, Qt::CaseInsensitive) == 0)
            return ch;
    }
    return nullptr;
}

void MainWindow::addDevice()
{
    DeviceManagerDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("添加设备"));
    connect(this, &MainWindow::usbDevicesChanged, &dlg, &DeviceManagerDialog::refreshPorts);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const CanDevice::Config cfg = dlg.config();
    if (Channel *other = usedBy(dlg.deviceType(), cfg.port, nullptr)) {
        QMessageBox::warning(this, QStringLiteral("添加设备"),
                             QStringLiteral("这个设备已经作为通道 %1 打开了。同一个硬件不能同时被两个通道使用。").arg(other->id));
        return;
    }
    if (Channel *ch = addChannel(dlg.deviceType(), cfg))
        // 与 ZCANPRO 一样：添加设备后需要点“启动”才开始收发
        showMessage(QStringLiteral("已添加 %1，点击“启动”开始工作").arg(channelLabel(ch)));
}

QString MainWindow::openFromArguments(const QStringList &args)
{
    // 选项的值；没有值（后面紧跟另一个 -- 选项）时为空
    auto value = [&](const QString &name) {
        const int i = args.indexOf(name);
        return (i >= 0 && i + 1 < args.size() && !args.at(i + 1).startsWith(QStringLiteral("--"))) ? args.at(i + 1) : QString();
    };
    QStringList done;

    // 0. 协议插件（命令行指定，便于测试和截图）：--protocol canopen
    const QString proto = value(QStringLiteral("--protocol"));
    if (!proto.isEmpty()) {
        ProtocolConfig cfg = m_protocol;
        cfg.protocol = proto;
        setProtocolConfig(cfg);
        done << QStringLiteral("协议：%1").arg(proto);
    }

    // 1. 设备
    const bool virt = args.contains(QStringLiteral("--virtual"));
    if (args.contains(QStringLiteral("--u2c2")) || virt) {
        CanDevice::Config cfg;
        if (const int v = value(QStringLiteral("--bitrate")).toInt())
            cfg.bitrate = v;
        cfg.fd = args.contains(QStringLiteral("--fd"));
        if (const int v = value(QStringLiteral("--data-bitrate")).toInt())
            cfg.dataBitrate = v;
        if (args.contains(QStringLiteral("--listen")))
            cfg.mode = CanDevice::ListenOnly;
        Channel *ch = addChannel(virt ? DeviceManagerDialog::Virtual : DeviceManagerDialog::U2c2, cfg);
        if (!ch)
            return QStringLiteral("错误：不能创建设备");
        if (args.contains(QStringLiteral("--start")))
            startChannel(ch);
        done << QStringLiteral("添加了 %1").arg(channelLabel(ch));
    }

    // 2. 录制：通道建好之后再开始，文件里才有通道说明
    if (args.contains(QStringLiteral("--record"))) {
        m_recordWidget->setChannelsInfo(channelsInfo());
        if (!m_recordWidget->startRecording(value(QStringLiteral("--record"))))
            return QStringLiteral("错误：不能开始录制");
        done << QStringLiteral("开始录制");
    }

    // 3. 回放
    const QString play = value(QStringLiteral("--play"));
    if (!play.isEmpty()) {
        if (!m_recordWidget->openPlayback(play))
            return QStringLiteral("错误：打不开录制文件");
        const QString to = value(QStringLiteral("--play-to"));
        if (!to.isEmpty() && !m_recordWidget->setOutputChannel(to.toInt()))
            return QStringLiteral("错误：通道 %1 不能发送").arg(to);
        if (auto *dock = findChild<QDockWidget *>(QStringLiteral("recordDock")))
            dock->raise();
        m_recordWidget->play();
        done << QStringLiteral("开始回放");
    }

    // 4. 直接打开固件升级对话框（测试/现场排查用）：--ota
    if (args.contains(QStringLiteral("--ota")))
        openOtaDialog();

    // 5. 直接打开插件的维护页（如 --plugin-page canopen，测试/现场排查用）
    const QString pluginPage = value(QStringLiteral("--plugin-page"));
    if (!pluginPage.isEmpty()) {
        openPluginDock(pluginPage);
        done << QStringLiteral("插件页：%1").arg(pluginPage);
    }

    return done.join(QStringLiteral("，"));
}

MainWindow::Channel *MainWindow::addChannel(DeviceManagerDialog::DeviceType type, const CanDevice::Config &cfg)
{
    CanDevice *dev = createDevice(type);
    if (!dev)
        return nullptr;

    auto *ch = new Channel;
    // 取最小的空闲通道号
    while (channelById(ch->id))
        ++ch->id;
    ch->type = type;
    ch->cfg = cfg;
    m_channels.append(ch);
    std::sort(m_channels.begin(), m_channels.end(), [](const Channel *a, const Channel *b) { return a->id < b->id; });
    attachDevice(ch, dev);

    refreshTargets();
    updateDeviceTree();
    // 选中新设备，工具栏的启动 / 停止就作用于它
    for (int i = 0; i < m_deviceTree->topLevelItemCount(); ++i)
        if (m_deviceTree->topLevelItem(i)->data(0, Qt::UserRole).toInt() == ch->id)
            m_deviceTree->setCurrentItem(m_deviceTree->topLevelItem(i));
    updateActions();
    return ch;
}

void MainWindow::editDevice(Channel *ch)
{
    if (!ch)
        return;
    DeviceManagerDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("通道 %1 设备设置").arg(ch->id));
    connect(this, &MainWindow::usbDevicesChanged, &dlg, &DeviceManagerDialog::refreshPorts);
    dlg.setCurrent(ch->type, ch->cfg);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const CanDevice::Config cfg = dlg.config();
    if (Channel *other = usedBy(dlg.deviceType(), cfg.port, ch)) {
        QMessageBox::warning(this, QStringLiteral("设备设置"),
                             QStringLiteral("这个设备已经作为通道 %1 打开了。").arg(other->id));
        return;
    }
    CanDevice *dev = createDevice(dlg.deviceType());
    if (!dev)
        return;

    const bool wasRunning = ch->running;
    stopChannel(ch);
    ch->lost = false;
    ch->dev->disconnect(this);
    ch->dev->deleteLater();
    ch->type = dlg.deviceType();
    ch->cfg = cfg;
    attachDevice(ch, dev);
    // 设备类型可能变了：驱动报文页的标题跟着变（串口报文 / USB报文）
    if (SerialLogWidget *log = m_chLogs.value(ch->id))
        m_tabs->setTabText(m_tabs->indexOf(log), logTitle(ch));
    refreshTargets();
    updateDeviceTree();
    updateActions();
    // 运行中修改参数（如数据域波特率）时，按新参数自动重新启动
    if (wasRunning)
        startChannel(ch);
    else
        showMessage(QStringLiteral("%1 设置已更新").arg(channelLabel(ch)));
}

void MainWindow::startChannel(Channel *ch)
{
    if (!ch || ch->running)
        return;
    if (!ch->dev->open(ch->cfg)) {
        updateDeviceTree();
        return;
    }
    ch->running = true;
    ch->lost = false;
    showMessage(QStringLiteral("%1 已启动").arg(channelLabel(ch)));
    refreshTargets();
    updateDeviceTree();
    updateActions();
}

void MainWindow::stopChannel(Channel *ch)
{
    if (!ch || !ch->running)
        return;
    ch->dev->close();
    ch->running = false;
    ch->hasBus = false;
    flushPending();
    showMessage(QStringLiteral("%1 已停止").arg(channelLabel(ch)));
    refreshTargets();
    updateDeviceTree();
    updateActions();
}

void MainWindow::closeChannel(Channel *ch)
{
    if (!ch)
        return;
    stopChannel(ch);
    ch->dev->disconnect(this);
    ch->dev->deleteLater();
    closeChannelTabs(ch->id);
    m_channels.removeOne(ch);
    delete ch;
    refreshTargets();
    updateDeviceTree();
    updateActions();
}

void MainWindow::startAll()
{
    for (Channel *ch : std::as_const(m_channels))
        startChannel(ch);
}

void MainWindow::stopAll()
{
    for (Channel *ch : std::as_const(m_channels)) {
        ch->lost = false;   // 手动全部停止：不再等插回
        stopChannel(ch);
    }
    updateDeviceTree();
}

// 把各通道的状态告诉发送面板
void MainWindow::refreshTargets()
{
    QVector<SendTarget> targets;
    for (const Channel *ch : std::as_const(m_channels)) {
        SendTarget t;
        t.channel = ch->id;
        t.name = QStringLiteral("通道 %1  %2").arg(ch->id).arg(ch->dev->name());
        t.canSend = ch->running && ch->cfg.mode != CanDevice::ListenOnly;
        t.fd = ch->cfg.fd;
        targets.append(t);
    }
    m_sendWidget->setTargets(targets);
    m_recordWidget->setTargets(targets);
    m_recordWidget->setChannelsInfo(channelsInfo());
    m_periodicWidget->setTargets(targets);
    m_cyphalWidget->setTargets(targets);
}

// ---- 通道视图

QString MainWindow::logTitle(const Channel *ch) const
{
    switch (ch->type) {
    case DeviceManagerDialog::Slcan:
    case DeviceManagerDialog::U2c:
        return QStringLiteral("通道 %1 串口报文").arg(ch->id);
    case DeviceManagerDialog::U2c2:
        return QStringLiteral("通道 %1 USB报文").arg(ch->id);
    default:
        return QStringLiteral("通道 %1 驱动报文").arg(ch->id);
    }
}

void MainWindow::openChannelView(Channel *ch)
{
    if (!ch)
        return;
    CanViewPage *page = m_chViews.value(ch->id);
    if (!page) {
        page = new CanViewPage(ch->id);
        page->setProtocolConfig(m_protocol);
        page->setMergeMode(m_actMerge->isChecked());
        page->setIdFilter(m_filterEdit->text());
        page->setDirection(FrameFilterProxy::Direction(m_dirFilter->currentIndex()));
        m_chViews.insert(ch->id, page);
        m_tabs->addTab(page, QStringLiteral("通道 %1 CAN视图").arg(ch->id));
        m_tabs->setTabToolTip(m_tabs->indexOf(page), QStringLiteral("只显示通道 %1（%2）的帧，从打开这一页时开始记录")
                                                          .arg(ch->id).arg(ch->dev->name()));
    }
    m_tabs->setCurrentWidget(page);
}

void MainWindow::openChannelLog(Channel *ch)
{
    if (!ch)
        return;
    SerialLogWidget *log = m_chLogs.value(ch->id);
    if (!log) {
        log = new SerialLogWidget(false);
        m_chLogs.insert(ch->id, log);
        m_tabs->addTab(log, logTitle(ch));
        m_tabs->setTabToolTip(m_tabs->indexOf(log), QStringLiteral("通道 %1（%2）的驱动与设备之间收发的原始数据")
                                                        .arg(ch->id).arg(ch->dev->name()));
        if (ch->type == DeviceManagerDialog::Virtual)
            showMessage(QStringLiteral("虚拟设备没有真实驱动，报文页不会有内容"));
    }
    m_tabs->setCurrentWidget(log);
}

void MainWindow::closeChannelTabs(int channel)
{
    if (QWidget *w = m_chViews.take(channel)) {
        m_tabs->removeTab(m_tabs->indexOf(w));
        w->deleteLater();
    }
    if (QWidget *w = m_chLogs.take(channel)) {
        m_tabs->removeTab(m_tabs->indexOf(w));
        w->deleteLater();
    }
}

void MainWindow::onTabCloseRequested(int index)
{
    QWidget *w = m_tabs->widget(index);
    if (w == m_allView || w == m_allLog)
        return;
    for (auto it = m_chViews.begin(); it != m_chViews.end(); ++it)
        if (it.value() == w) {
            m_chViews.erase(it);
            break;
        }
    for (auto it = m_chLogs.begin(); it != m_chLogs.end(); ++it)
        if (it.value() == w) {
            m_chLogs.erase(it);
            break;
        }
    m_tabs->removeTab(index);
    w->deleteLater();
}

CanViewPage *MainWindow::currentPage() const
{
    return qobject_cast<CanViewPage *>(m_tabs->currentWidget());
}

QList<CanViewPage *> MainWindow::pages() const
{
    QList<CanViewPage *> list{m_allView};
    for (CanViewPage *p : m_chViews)
        list.append(p);
    return list;
}

// ---- 显示

// 清空当前页；当前页是“CAN视图（全部）”时清空所有 CAN 视图和收发计数
void MainWindow::clearView()
{
    if (auto *log = qobject_cast<SerialLogWidget *>(m_tabs->currentWidget())) {
        log->clear();
        return;
    }
    CanViewPage *page = currentPage();
    if (page && page != m_allView) {
        page->clear();
        updateStats();
        return;
    }
    m_pending.clear();
    for (CanViewPage *p : pages())
        p->clear();
    m_rxCount = 0;
    m_txCount = 0;
    m_rxAtLastStat = 0;
    updateStats();
}

void MainWindow::openProtocolConfig()
{
    ProtocolConfigDialog dlg(m_protocol, this);
    if (dlg.exec() == QDialog::Accepted)
        setProtocolConfig(dlg.config());
}

void MainWindow::openOtaDialog()
{
#ifdef HAVE_WINUSB
    // WinUSB 设备同一时间只能被一个句柄打开：升级前先关掉占着设备的 U2C v2 通道
    QList<Channel *> u2c2;
    for (Channel *ch : std::as_const(m_channels))
        if (ch->type == DeviceManagerDialog::U2c2)
            u2c2.append(ch);
    if (!u2c2.isEmpty()) {
        if (QMessageBox::question(this, QStringLiteral("固件升级"),
                                  QStringLiteral("升级前需要关闭已打开的 U2C v2 设备（%1 个），继续吗？").arg(u2c2.size()))
            != QMessageBox::Yes)
            return;
        for (Channel *ch : u2c2)
            closeChannel(ch);
    }
    OtaDialog dlg(this);
    dlg.exec();
#else
    QMessageBox::information(this, QStringLiteral("固件升级"),
                             QStringLiteral("本次构建没有 WinUSB，不能升级 U2C v2 固件。"));
#endif
}

void MainWindow::setProtocolConfig(const ProtocolConfig &cfg)
{
    m_protocol = cfg;
    // 配置里记的插件可能已经被删掉或改名：回到“无”，不要留下一个永远解析不了的协议
    if (!m_protocol.protocol.isEmpty() && !PluginManager::instance().find(m_protocol.protocol)) {
        showMessage(QStringLiteral("协议插件 \"%1\" 没有加载，已回到“无”").arg(m_protocol.protocol), 8000);
        m_protocol.protocol.clear();
    }
    for (CanViewPage *p : pages())
        p->setProtocolConfig(m_protocol);
    m_protocol.save();

    const QSignalBlocker blocker(m_protocolCombo);
    m_protocolCombo->setCurrentIndex(qMax(0, m_protocolCombo->findData(m_protocol.protocol)));
}

// ---- 协议插件

// 下拉框的第一项是“无”（原始报文），后面按插件显示名排列
void MainWindow::refreshProtocolCombo()
{
    const QSignalBlocker blocker(m_protocolCombo);
    m_protocolCombo->clear();
    m_protocolCombo->addItem(QStringLiteral("无"), QString());
    for (const PluginManager::Entry &p : PluginManager::instance().entries())
        m_protocolCombo->addItem(p.name, p.id);
    const int index = m_protocolCombo->findData(m_protocol.protocol);
    m_protocolCombo->setCurrentIndex(index >= 0 ? index : 0);
}

void MainWindow::refreshPluginMenu()
{
    if (!m_pluginMenu)
        return;
    m_pluginMenu->clear();

    m_pluginMenu->addAction(QStringLiteral("重新扫描插件"), this, &MainWindow::rescanPlugins);
    m_pluginMenu->addAction(QStringLiteral("打开插件目录"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(PluginManager::searchDirs().first()));
    });
    m_pluginMenu->addSeparator();

    const QVector<PluginManager::Entry> &entries = PluginManager::instance().entries();
    if (entries.isEmpty()) {
        QAction *none = m_pluginMenu->addAction(QStringLiteral("（没有加载任何协议插件）"));
        none->setEnabled(false);
    }
    for (const PluginManager::Entry &p : entries) {
        QAction *info = m_pluginMenu->addAction(QStringLiteral("%1  [%2]  v%3").arg(p.name, p.id, p.version));
        info->setToolTip(QStringLiteral("%1\n文件：%2").arg(p.description, p.filePath));
        if (p.hasConfigPage && p.iface) {
            // 有维护页的插件（如 CANopen）直接打开底部停靠页
            const QString id = p.id;
            info->setEnabled(true);
            connect(info, &QAction::triggered, this, [this, id] { openPluginDock(id); });
        } else {
            info->setEnabled(false);
        }
    }

    if (!PluginManager::instance().errors().isEmpty()) {
        m_pluginMenu->addSeparator();
        QMenu *failed = m_pluginMenu->addMenu(QStringLiteral("加载失败 (%1)")
                                                  .arg(PluginManager::instance().errors().size()));
        for (const QString &error : PluginManager::instance().errors()) {
            QAction *item = failed->addAction(error);
            item->setEnabled(false);
        }
    }
}

void MainWindow::rescanPlugins()
{
    const int added = PluginManager::instance().loadAll();
    refreshProtocolCombo();
    refreshPluginMenu();
    const int failed = PluginManager::instance().errors().size();
    if (failed)
        showMessage(QStringLiteral("新加载 %1 个插件，%2 个失败（见“插件”菜单）").arg(added).arg(failed), 10000);
    else if (added)
        showMessage(QStringLiteral("新加载 %1 个插件").arg(added));
    else
        showMessage(QStringLiteral("没有发现新插件（换插件 DLL 需要重启程序）"), 8000);
}

// 过滤条件作用于所有 CAN 视图
void MainWindow::applyFilter()
{
    bool ok = true;
    for (CanViewPage *p : pages()) {
        ok = p->setIdFilter(m_filterEdit->text()) && ok;
        p->setDirection(FrameFilterProxy::Direction(m_dirFilter->currentIndex()));
    }
    if (!ok) {
        m_filterEdit->setStyleSheet(QStringLiteral("QLineEdit { background: #fde2e2; }"));
        showMessage(QStringLiteral("ID过滤格式错误，示例：123, 200-2FF, 18FEF100"));
        return;
    }
    m_filterEdit->setStyleSheet(QString());
    updateStats();
}

void MainWindow::onFramesReceived(int channel, const QVector<CanFrame> &frames)
{
    for (const CanFrame &f : frames) {
        if (f.tx)
            ++m_txCount; // 设备确认发送的帧
        else
            ++m_rxCount;
    }
    QVector<CanFrame> list = frames;
    for (CanFrame &f : list)
        f.channel = channel;   // 设备不知道自己是第几个通道，这里统一标上
    // 插件（CANopen 维护页）需要在暂停显示时也照常收帧
    if (BusAdapter *bus = m_busAdapters.value(channel))
        for (const CanFrame &f : list)
            bus->deliver(f);
    m_recordWidget->record(list);   // 暂停显示时也照常录制
    if (m_actPause->isChecked())
        return;
    m_pending += list;
}

// 回放：只显示时直接放进视图；发送时交给通道，显示设备实际发出的帧
void MainWindow::onPlaybackFrames(const QVector<CanFrame> &frames, int sendChannel)
{
    if (sendChannel < 0) {
        if (!m_actPause->isChecked())
            m_pending += frames;
        return;
    }
    Channel *ch = channelById(sendChannel);
    if (!ch || !ch->running) {
        showMessage(QStringLiteral("回放的目标通道 %1 没有启动").arg(sendChannel));
        return;
    }
    int failed = 0;
    for (CanFrame f : frames) {
        f.channel = sendChannel;
        if (f.fd && !ch->cfg.fd)
            continue;   // CAN FD 帧发不到经典 CAN 通道
        bool ok = false;
        onSendFrame(f, &ok);
        if (!ok)
            ++failed;
    }
    if (failed)
        showMessage(QStringLiteral("回放发送：%1 帧没有发出（发送队列满或通道不能发送），可以降低回放速度").arg(failed));
}

// 录制文件里记下各通道的设备和参数
QString MainWindow::channelsInfo() const
{
    static const char *modes[] = {"正常", "只听", "回环"};
    QStringList lines;
    for (const Channel *ch : std::as_const(m_channels)) {
        const CanDevice::Config &c = ch->cfg;
        lines << QStringLiteral("通道 %1  %2  %3 %4%5  %6%7")
                     .arg(ch->id)
                     .arg(ch->dev->name())
                     .arg(c.fd ? QStringLiteral("CANFD") : QStringLiteral("CAN"))
                     .arg(c.bitrate)
                     .arg(c.fd ? QStringLiteral("/%1").arg(c.dataBitrate) : QString())
                     .arg(QString::fromUtf8(modes[qBound(0, int(c.mode), 2)]))
                     .arg(ch->running ? QString() : QStringLiteral("（未启动）"));
    }
    return lines.join(QLatin1Char('\n'));
}

void MainWindow::onSendFrame(const CanFrame &frame, bool *accepted)
{
    *accepted = false;
    Channel *ch = channelById(frame.channel);
    if (!ch || !ch->running)
        return;

    CanFrame f = frame;
    f.tx = true;
    f.timestampUs = ch->dev->nowUs();
    f.sysTime = QDateTime::currentDateTime();
    if (!ch->dev->send(f))
        return;

    *accepted = true;
    if (ch->dev->confirmsTx())
        return; // 设备发送完成后自己上报，时间戳更准确，也能看到失败
    ++m_txCount;
    m_recordWidget->record({f});
    if (!m_actPause->isChecked())
        m_pending.append(f);
}

void MainWindow::flushPending()
{
    if (m_pending.isEmpty())
        return;

    QVector<CanFrame> frames;
    frames.swap(m_pending);
    // 每页只收自己通道的帧
    for (CanViewPage *p : pages())
        p->appendFrames(frames, m_actScroll->isChecked());
}

// 收发计数与当前页的行数；接收速率由 1 秒定时器单独更新
void MainWindow::updateStats()
{
    m_lblRx->setText(QStringLiteral("接收: %1").arg(m_rxCount));
    m_lblTx->setText(QStringLiteral("发送: %1").arg(m_txCount));
    const CanViewPage *page = currentPage();
    m_lblRows->setText((page ? page : m_allView)->rowsText());
}

static QString rateText(int rate)
{
    if (rate >= 1000000 && rate % 1000000 == 0)
        return QStringLiteral("%1M").arg(rate / 1000000);
    return QStringLiteral("%1k").arg(rate / 1000);
}

void MainWindow::updateDeviceTree()
{
    const Channel *selected = nullptr;
    if (!m_deviceTree->selectedItems().isEmpty())
        selected = channelById(m_deviceTree->selectedItems().first()->data(0, Qt::UserRole).toInt());
    const QSignalBlocker blocker(m_deviceTree);
    m_deviceTree->clear();

    if (m_channels.isEmpty()) {
        auto *item = new QTreeWidgetItem(m_deviceTree, {QStringLiteral("(无设备，点击“添加设备”)"), QString()});
        item->setForeground(0, QColor(0x99, 0x99, 0x99));
        item->setData(0, Qt::UserRole, -1);
        m_lblDevice->setText(QStringLiteral("设备: 未打开"));
        return;
    }

    const QString modeText[] = {QStringLiteral("正常"), QStringLiteral("只听"), QStringLiteral("回环")};
    int running = 0;
    for (const Channel *ch : std::as_const(m_channels)) {
        running += ch->running ? 1 : 0;
        const CanDevice::Config &cfg = ch->running ? ch->dev->config() : ch->cfg;
        const QString state = ch->running ? QStringLiteral("运行") : ch->lost ? QStringLiteral("已断开，等待插回") : QStringLiteral("停止");
        auto *devItem = new QTreeWidgetItem(m_deviceTree, {QStringLiteral("通道 %1  %2").arg(ch->id).arg(ch->dev->name()), state});
        devItem->setIcon(0, style()->standardIcon(QStyle::SP_DriveNetIcon));
        devItem->setForeground(1, ch->running ? QColor(0x1E, 0x9E, 0x4A) : ch->lost ? QColor(0xD9, 0x7A, 0x1E) : QColor(0xC0, 0x40, 0x40));
        QFont bold = devItem->font(0);
        bold.setBold(true);
        devItem->setFont(0, bold);
        // U2C v2 的“端口”是很长的 Windows 设备路径，序列号已在设备信息中显示
        if (ch->type != DeviceManagerDialog::Virtual && ch->type != DeviceManagerDialog::U2c2 && !cfg.port.isEmpty())
            new QTreeWidgetItem(devItem, {QStringLiteral("端口: %1").arg(cfg.port), QString()});
        for (const QString &line : ch->dev->infoLines())
            new QTreeWidgetItem(devItem, {line, QString()});
        new QTreeWidgetItem(devItem, {QStringLiteral("协议: %1").arg(cfg.fd ? QStringLiteral("CANFD") : QStringLiteral("CAN")), QString()});
        new QTreeWidgetItem(devItem, {QStringLiteral("仲裁域: %1bps").arg(rateText(cfg.bitrate)), QString()});
        if (cfg.fd)
            new QTreeWidgetItem(devItem, {QStringLiteral("数据域: %1bps").arg(rateText(cfg.dataBitrate)), QString()});
        new QTreeWidgetItem(devItem, {QStringLiteral("模式: %1").arg(modeText[cfg.mode]), QString()});
        if (ch->running && ch->hasBus) {
            const CanBusStatus &b = ch->bus;
            auto *bus = new QTreeWidgetItem(devItem, {QStringLiteral("总线: TEC %1 / REC %2  最近错误: %3")
                                                          .arg(b.tec).arg(b.rec).arg(b.lastErrorText()),
                                                      b.stateText()});
            const QColor c = b.state == CanBusStatus::ErrorActive ? QColor(0x1E, 0x9E, 0x4A)
                           : b.state == CanBusStatus::ErrorWarning ? QColor(0xD9, 0x7A, 0x1E)
                                                                   : QColor(0xD0, 0x30, 0x30);
            bus->setForeground(1, c);
            if (b.busErrors)
                new QTreeWidgetItem(devItem, {QStringLiteral("错误帧: %1").arg(b.busErrors), QString()});
            if (b.rxOverruns || b.txDropped)
                new QTreeWidgetItem(devItem, {QStringLiteral("接收溢出 %1  发送丢弃 %2").arg(b.rxOverruns).arg(b.txDropped), QString()});
        }
        // 子项也记通道号：点哪一行都能选中这个通道
        devItem->setData(0, Qt::UserRole, ch->id);
        for (int i = 0; i < devItem->childCount(); ++i)
            devItem->child(i)->setData(0, Qt::UserRole, ch->id);
        if (ch == selected)
            devItem->setSelected(true);
    }
    m_deviceTree->expandAll();

    if (m_channels.size() == 1) {
        const Channel *ch = m_channels.first();
        m_lblDevice->setText(QStringLiteral("设备: %1 [%2]").arg(ch->dev->name(),
                             ch->running ? QStringLiteral("运行") : ch->lost ? QStringLiteral("已断开") : QStringLiteral("停止")));
    } else {
        m_lblDevice->setText(QStringLiteral("设备: %1 个，运行 %2 个").arg(m_channels.size()).arg(running));
    }
}

void MainWindow::updateActions()
{
    const Channel *ch = selectedChannel();
    m_actEdit->setEnabled(ch != nullptr);
    m_actOpenView->setEnabled(ch != nullptr);
    m_actOpenLog->setEnabled(ch != nullptr);
    m_actStart->setEnabled(ch && !ch->running);
    m_actStop->setEnabled(ch && ch->running);
    m_actClose->setEnabled(ch != nullptr);
    bool anyStopped = false, anyRunning = false;
    for (const Channel *c : std::as_const(m_channels)) {
        anyStopped = anyStopped || !c->running;
        anyRunning = anyRunning || c->running;
    }
    m_actStartAll->setEnabled(anyStopped);
    m_actStopAll->setEnabled(anyRunning || std::any_of(m_channels.begin(), m_channels.end(), [](const Channel *c) { return c->lost; }));
}

// 保存当前页（当前不是 CAN 视图时保存“全部”）显示的内容
void MainWindow::saveData()
{
    CanViewPage *page = currentPage() ? currentPage() : m_allView;
    const QString prefix = page->channel() < 0 ? QStringLiteral("can") : QStringLiteral("can_ch%1").arg(page->channel());
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存数据"),
        QStringLiteral("%1_%2.csv").arg(prefix, QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss"))),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    QString error;
    const int rows = page->saveCsv(path, &error);
    if (rows < 0) {
        QMessageBox::warning(this, QStringLiteral("保存数据"), QStringLiteral("无法写入文件：%1").arg(error));
        return;
    }
    showMessage(QStringLiteral("已保存 %1 帧到 %2").arg(rows).arg(path));
}
