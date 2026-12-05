#pragma once

#include "canframe.h"
#include "channelselector.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

// Cyphal 发布面板：上位机按 Cyphal/CAN 编码，经所选通道（开发板）发到总线上
//   - Heartbeat：uavcan.node.Heartbeat.1.0，主题 7509，1 Hz
//   - 自定义主题：u32 计数 + float32×4 仿真值（20 字节）。CAN 下是 4 帧的多帧传输（20 字节 + 2 字节 CRC，每帧 7 字节），CAN FD 下单帧
class CyphalPublishWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CyphalPublishWidget(QWidget *parent = nullptr);

    void setTargets(const QVector<SendTarget> &targets);

signals:
    void frameReady(const CanFrame &frame, bool *accepted);
    void message(const QString &text);

public slots:
    void start();
    void stop();

private:
    void onTick();
    void onTargetChanged();
    bool publish(int subject, const QByteArray &payload, quint8 &transferId);
    void updateUi();

    ChannelSelector *m_channel;
    QSpinBox *m_nodeId;
    QComboBox *m_priority;
    QLabel *m_frameInfo;

    QCheckBox *m_hbEnable;
    QComboBox *m_hbHealth;
    QComboBox *m_hbMode;
    QSpinBox *m_hbVendor;

    QCheckBox *m_customEnable;
    QSpinBox *m_customSubject;
    QSpinBox *m_customPeriod;

    QPushButton *m_startBtn;
    QPushButton *m_stopBtn;
    QLabel *m_status;

    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_nextHeartbeat = 0;
    qint64 m_nextCustom = 0;
    quint8 m_hbTid = 0;
    quint8 m_customTid = 0;
    quint32 m_counter = 0;
    quint64 m_transfers = 0;
    quint64 m_frames = 0;
    int m_activeChannel = -1;
};
