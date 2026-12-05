#pragma once

#include "canviewhost.h"

#include <QElapsedTimer>
#include <QWidget>

class QComboBox;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;

class SdoClient;
class CanOpenOta;

// CANopen 维护页：选通道、读身份、NMT 静默、0x1F51 进 bootloader、0x1F50 分段升级。
// 由 can_open 插件创建，主程序通过 CanViewHost 提供运行中的通道。
class CanOpenPage : public QWidget
{
    Q_OBJECT
public:
    explicit CanOpenPage(CanViewHost *host, QWidget *parent = nullptr);
    ~CanOpenPage() override;

private:
    void refreshChannels();
    void onChannelChanged();
    void readInfo();
    void browseImage();
    void startUpdate();
    void setBusy(bool busy, bool keepMarqueeButton = false);
    void startMarquee();
    void stopMarquee();
    void sendMarqueeStep();
    void onMasterToggle(bool on);
    void updateMasterStatus();
    bool masterOnline() const;
    bool writeMasterControl(int value, QString *error);
    bool configureRpdoSync(const QVector<int> &nodes, bool sync, QString *error);
    void releaseMasterOnExit();
    void log(const QString &text);
    CanViewBus *currentBus() const;

    CanViewHost *m_host = nullptr;
    QComboBox *m_channel = nullptr;
    QSpinBox *m_node = nullptr;
    QLineEdit *m_image = nullptr;
    QLineEdit *m_mute = nullptr;
    QLabel *m_device = nullptr;
    QProgressBar *m_progress = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_readBtn = nullptr;
    QPushButton *m_browseBtn = nullptr;
    QPushButton *m_startBtn = nullptr;
    QLineEdit *m_marqueeNodes = nullptr;
    QSpinBox *m_marqueeInterval = nullptr;
    QCheckBox *m_syncCheck = nullptr;
    QPushButton *m_marqueeBtn = nullptr;
    QTimer *m_marqueeTimer = nullptr;
    QVector<int> m_marqueeTargets;
    int m_marqueeStep = 0;
    bool m_marqueeSync = false;
    QSpinBox *m_masterNode = nullptr;
    QPushButton *m_masterBtn = nullptr;
    QLabel *m_masterStatus = nullptr;
    QTimer *m_masterTimer = nullptr;
    QElapsedTimer m_masterSeen;
    bool m_masterHeld = false;
    SdoClient *m_sdo = nullptr;
    CanOpenOta *m_ota = nullptr;
    QVector<CanViewBus *> m_buses;
    bool m_busy = false;
};
