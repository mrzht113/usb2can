#pragma once

#include "candevice.h"

#include <QHash>
#include <QQueue>

class WinUsbLink;

// U2C v2：原生 USB（WinUSB 批量端点）设备，协议见 usb2can/protocol/U2C2_PROTOCOL.md
class U2c2Device : public CanDevice
{
    Q_OBJECT
public:
    struct Info
    {
        quint16 protoVersion = 0;
        quint16 fwVersion = 0;
        quint16 hwVersion = 0;
        int channels = 0;
        quint32 features = 0;
        quint32 canClock = 0;
        int txCredits = 0;
        int maxInTransfer = 0;
        int maxOutTransfer = 0;
        QString serial;
        QString name;
    };

    // 设备管理对话框使用：(设备路径, 显示名)
    static QList<QPair<QString, QString>> availableDevices();

    explicit U2c2Device(QObject *parent = nullptr);
    ~U2c2Device() override;

    QString name() const override;
    bool open(const Config &cfg) override;
    void close() override;
    bool isOpen() const override { return m_open; }
    bool send(const CanFrame &frame) override;
    bool confirmsTx() const override { return true; }
    QStringList infoLines() const override;

    const Info &info() const { return m_info; }
    int pendingTx() const { return m_txQueue.size() + m_inflight.size(); }

    // 批量 IN 合并延迟（微秒）：0 = 有数据立即上报，适合低延迟；调大可提高吞吐
    void setInLatencyUs(int us) { m_inLatencyUs = us; }

private:
    bool command(quint8 request, const QByteArray &payload, QString *error, int timeoutMs = 1000);
    void fail(const QString &message);
    void onTransfer(const QByteArray &data);
    void handleFrame(const QByteArray &data, int pos, int length, QVector<CanFrame> &rx);
    void pumpTx();
    quint64 extendTimestamp(quint32 us);

    WinUsbLink *m_link = nullptr;
    bool m_open = false;
    Info m_info;
    QString m_timingText;
    int m_inLatencyUs = 0;

    QQueue<CanFrame> m_txQueue;
    QHash<quint16, CanFrame> m_inflight;
    quint16 m_nextHandle = 1;
    int m_credits = 0;

    quint32 m_lastTs = 0;
    quint64 m_tsHigh = 0;
    quint32 m_busErrors = 0;   // 设备报告的错误帧累计数
};
