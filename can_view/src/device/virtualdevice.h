#pragma once

#include "candevice.h"

#include <QTimer>

// 虚拟设备：模拟总线上几个周期报文；回环模式下把发送的帧原样收回。
class VirtualDevice : public CanDevice
{
    Q_OBJECT
public:
    explicit VirtualDevice(QObject *parent = nullptr);

    QString name() const override { return QStringLiteral("虚拟设备"); }
    bool open(const Config &cfg) override;
    void close() override;
    bool isOpen() const override { return m_open; }
    bool send(const CanFrame &frame) override;

private:
    struct SimMessage
    {
        quint32 id;
        bool extended;
        bool fd;
        int len;
        int periodTicks;
    };

    void onTick();
    void flushEcho();

    QTimer m_timer;
    QVector<SimMessage> m_sims;
    QVector<CanFrame> m_echo;
    quint64 m_tick = 0;
    bool m_open = false;
};
