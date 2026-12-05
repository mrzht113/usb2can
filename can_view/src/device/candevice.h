#pragma once

#include "canframe.h"

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QVector>

// 设备上报的总线状态（支持的设备才有）
struct CanBusStatus
{
    enum State { Stopped, ErrorActive, ErrorWarning, ErrorPassive, BusOff };

    State state = Stopped;
    int tec = 0;
    int rec = 0;
    int lastError = 0; // 0 无 1 填充 2 格式 3 应答 4 位1 5 位0 6 CRC
    quint32 rxOverruns = 0;
    quint32 txDropped = 0;
    quint32 rxFrames = 0;      // 设备收到的帧（控制器层面，含没送到上位机的）
    quint32 txFrames = 0;
    quint32 busErrors = 0;     // 打开通道以来的总线错误帧数（设备支持 BUS_ERROR 记录时）

    QString stateText() const
    {
        switch (state) {
        case ErrorActive: return QStringLiteral("主动错误");
        case ErrorWarning: return QStringLiteral("错误警告");
        case ErrorPassive: return QStringLiteral("被动错误");
        case BusOff: return QStringLiteral("总线关闭");
        default: return QStringLiteral("停止");
        }
    }

    QString lastErrorText() const
    {
        static const char *names[] = {"无", "填充错误", "格式错误", "应答错误", "位1错误", "位0错误", "CRC错误"};
        return QString::fromUtf8(names[qBound(0, lastError, 6)]);
    }
};

class CanDevice : public QObject
{
    Q_OBJECT
public:
    enum Mode { Normal, ListenOnly, Loopback };

    struct Config
    {
        QString port;               // 串口名（虚拟设备忽略）
        int serialBaud = 2000000;   // 串口波特率
        bool fd = false;            // CANFD 协议
        int bitrate = 500000;       // 仲裁域波特率
        int dataBitrate = 2000000;  // 数据域波特率（CANFD）
        int nominalSp = 875;        // 仲裁域采样点，千分比（设备自行计算位时序时使用）
        int dataSp = 750;           // 数据域采样点，千分比
        Mode mode = Normal;
    };

    explicit CanDevice(QObject *parent = nullptr) : QObject(parent) {}
    ~CanDevice() override = default;

    virtual QString name() const = 0;
    virtual bool open(const Config &cfg) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual bool send(const CanFrame &frame) = 0;

    // true：设备在帧真正发出（或失败）后，自己通过 framesReceived 上报 tx=true 的帧，
    // 上位机不要在调用 send() 时自行显示
    virtual bool confirmsTx() const { return false; }
    // 设备信息（固件版本、序列号、实际位时序等），显示在设备列表中
    virtual QStringList infoLines() const { return {}; }

    const Config &config() const { return m_cfg; }
    quint64 nowUs() const { return m_clock.isValid() ? quint64(m_clock.nsecsElapsed() / 1000) : 0; }

signals:
    void framesReceived(const QVector<CanFrame> &frames);
    void errorOccurred(const QString &message);
    // 硬件已不可用（USB 拔出、串口消失）。设备已停止收发，上位机应停止通道，等设备插回后重新打开
    void deviceLost(const QString &reason);
    // 底层原始报文（如 SLCAN 的 ASCII 命令行），供调试显示
    void rawTraffic(bool tx, const QByteArray &data);
    void busStatusChanged(const CanBusStatus &status);

protected:
    void startClock() { m_clock.start(); }

    Config m_cfg;

private:
    QElapsedTimer m_clock;
};
