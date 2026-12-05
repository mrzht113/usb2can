#pragma once

#include "candevice.h"
#include "canviewhost.h"
#include "channelselector.h"
#include "devicemanagerdialog.h"
#include "protocolconfig.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QTimer>
#include <QVector>

class CanViewPage;
class CyphalPublishWidget;
class PeriodicSendWidget;
class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QTabWidget;
class QTreeWidget;
class RecordWidget;
class SendWidget;
class SerialLogWidget;

class MainWindow : public QMainWindow, public CanViewHost
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // CanViewHost：把正在运行的通道暴露给插件（CANopen 维护页等）
    QVector<CanViewBus *> buses() const override;
    QWidget *dialogParent() override;
    void setBusy(bool busy, const QString &text = QString()) override;
    bool openPluginPage(const QString &pluginId) override;

    // 命令行打开设备（便于测试、截图）：
    //   can_view --u2c2|--virtual [--bitrate 500000] [--fd] [--data-bitrate 2000000] [--listen] [--start]
    //            [--protocol canopen]      选择协议插件
    //            [--ota]                   直接打开固件升级对话框
    //            [--plugin-page canopen]   直接打开某个插件的配置页
    //            [--record [文件.canrec]]   启动后开始录制
    //   can_view --play 文件.canrec [--play-to 通道]   打开录制文件并开始回放（默认只显示）
    // 返回说明文字，出错时以“错误”开头
    QString openFromArguments(const QStringList &args);

signals:
    // 系统里的 USB 设备 / 串口有插拔（已去抖），打开着的设备对话框据此刷新列表
    void usbDevicesChanged();

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void closeEvent(QCloseEvent *event) override;

private:
    // 一个设备就是一个通道：通道号显示在“源通道”列，发送时按通道号选设备
    struct Channel
    {
        int id = 0;
        CanDevice *dev = nullptr;
        DeviceManagerDialog::DeviceType type = DeviceManagerDialog::Virtual;
        CanDevice::Config cfg;
        bool running = false;
        bool lost = false;            // 运行中设备被拔出，等待插回
        int reconnectFailures = 0;
        CanBusStatus bus;
        bool hasBus = false;
    };

    // 把 Channel 包装成插件用的 CanViewBus
    class BusAdapter;

    void createActions();
    void createMenus();
    void createToolBar();
    void createDocks();
    void createStatusBar();

    // 协议插件：下拉框和“插件”菜单都按已加载的插件生成
    void refreshProtocolCombo();
    void refreshPluginMenu();
    void rescanPlugins();
    // 把插件配置页放进底部停靠区（和发送/录制同一区域，报文表格仍然可见）
    void openPluginDock(const QString &pluginId);

    // 设备 / 通道
    void addDevice();
    Channel *addChannel(DeviceManagerDialog::DeviceType type, const CanDevice::Config &cfg);
    void editDevice(Channel *ch);
    CanDevice *createDevice(DeviceManagerDialog::DeviceType type);
    void attachDevice(Channel *ch, CanDevice *dev);
    Channel *usedBy(DeviceManagerDialog::DeviceType type, const QString &port, const Channel *except) const;
    void startChannel(Channel *ch);
    void stopChannel(Channel *ch);
    void closeChannel(Channel *ch);
    void startAll();
    void stopAll();
    Channel *selectedChannel() const;
    Channel *channelById(int id) const;
    QString channelLabel(const Channel *ch) const;
    void refreshTargets();

    // USB 插拔：拔出时停止该通道并标记为断开，插回后按原配置自动重新启动
    void registerHotplug();
    void onHotplug();
    void onDeviceLost(Channel *ch, const QString &reason);
    void tryReconnect();
    bool devicePresent(const Channel *ch) const;

    // 视图：全部通道的 CAN 视图 / 驱动报文常驻；每个通道可以另开自己的两种视图
    void openChannelView(Channel *ch);
    void openChannelLog(Channel *ch);
    void closeChannelTabs(int channel);
    QString logTitle(const Channel *ch) const;
    CanViewPage *currentPage() const;
    QList<CanViewPage *> pages() const;
    void onTabCloseRequested(int index);

    void clearView();
    void saveData();
    void applyFilter();
    void openProtocolConfig();
    // 固件升级对话框（先把占着设备的 U2C v2 通道关掉）
    void openOtaDialog();
    void setProtocolConfig(const ProtocolConfig &cfg);
    void onFramesReceived(int channel, const QVector<CanFrame> &frames);
    void onSendFrame(const CanFrame &frame, bool *accepted);
    void onPlaybackFrames(const QVector<CanFrame> &frames, int sendChannel);
    QString channelsInfo() const;
    void flushPending();
    void updateStats();
    void updateDeviceTree();
    void updateActions();
    void showMessage(const QString &text, int timeoutMs = 5000);

    QList<Channel *> m_channels;
    mutable QHash<int, BusAdapter *> m_busAdapters;
    QTimer m_hotplugTimer;            // 插拔通知去抖
    QTimer m_reconnectTimer;          // 有通道断开时每秒检查设备是否插回
    void *m_devNotify = nullptr;      // HDEVNOTIFY

    QTabWidget *m_tabs;
    CanViewPage *m_allView;                   // 全部通道
    SerialLogWidget *m_allLog;                // 全部通道的驱动报文，每行标通道号
    QHash<int, CanViewPage *> m_chViews;      // 通道号 → 该通道的 CAN 视图
    QHash<int, SerialLogWidget *> m_chLogs;   // 通道号 → 该通道的驱动报文
    ProtocolConfig m_protocol;
    QTreeWidget *m_deviceTree;
    SendWidget *m_sendWidget;
    CyphalPublishWidget *m_cyphalWidget;
    PeriodicSendWidget *m_periodicWidget;
    RecordWidget *m_recordWidget;

    QAction *m_actDevice;
    QAction *m_actEdit;
    QAction *m_actOpenView;
    QAction *m_actOpenLog;
    QAction *m_actStart;
    QAction *m_actStop;
    QAction *m_actStartAll;
    QAction *m_actStopAll;
    QAction *m_actClose;
    QAction *m_actClear;
    QAction *m_actPause;
    QAction *m_actScroll;
    QAction *m_actMerge;
    QAction *m_actSave;
    QAction *m_actProtocol;
    QAction *m_actBusConfig;
    QAction *m_actRecord;

    QLineEdit *m_filterEdit;
    QComboBox *m_dirFilter;
    QComboBox *m_protocolCombo;
    QMenu *m_pluginMenu = nullptr;
    QHash<QString, QDockWidget *> m_pluginDocks;
    bool m_busy = false;

    QLabel *m_lblDevice;
    QLabel *m_lblRx;
    QLabel *m_lblTx;
    QLabel *m_lblRate;
    QLabel *m_lblRows;

    QVector<CanFrame> m_pending;
    QTimer m_refreshTimer;
    QTimer m_statsTimer;
    quint64 m_rxCount = 0;
    quint64 m_txCount = 0;
    quint64 m_rxAtLastStat = 0;
};
