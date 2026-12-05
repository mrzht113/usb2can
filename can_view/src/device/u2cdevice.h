#pragma once

#include "candevice.h"

#include <QHash>
#include <QQueue>

class ByteTransport;

// U2C 二进制协议设备（自研 USB2CAN 固件），协议见 usb2can/protocol/U2C_PROTOCOL.md
class U2cDevice : public CanDevice
{
    Q_OBJECT
public:
    struct Info
    {
        quint16 protoVersion = 0;
        quint16 fwVersion = 0;
        quint16 hwVersion = 0;
        int channels = 0;
        int txQueueDepth = 0;
        quint32 features = 0;
        quint32 canClock = 0;
        quint32 maxNominalBitrate = 0;
        quint32 maxDataBitrate = 0;
        int maxPayload = 0;
        QString serial;
        QString name;
    };

    explicit U2cDevice(QObject *parent = nullptr);
    ~U2cDevice() override;

    QString name() const override;
    bool open(const Config &cfg) override;
    void close() override;
    bool isOpen() const override { return m_open; }
    bool send(const CanFrame &frame) override;
    bool confirmsTx() const override { return true; }
    QStringList infoLines() const override;

    const Info &info() const { return m_info; }
    int pendingTx() const { return m_txQueue.size() + m_inflight.size(); }

private:
    QByteArray buildPacket(quint8 type, quint8 seq, const QByteArray &payload) const;
    void writePacket(quint8 type, quint8 seq, const QByteArray &payload);
    bool transact(quint8 type, const QByteArray &payload, quint8 expectType, QByteArray *reply, int timeoutMs = 800);
    bool command(quint8 type, const QByteArray &payload, QByteArray *extra, QString *error);

    void onData(const QByteArray &data);
    void handlePacket(quint8 type, quint8 seq, const QByteArray &payload);
    void handleRxFrames(const QByteArray &payload);
    void handleTxEvents(const QByteArray &payload);
    void handleStatus(const QByteArray &payload);
    void pumpTx();
    quint64 extendTimestamp(quint32 us);
    void fail(const QString &message);

    ByteTransport *m_transport = nullptr;
    QByteArray m_rx;
    bool m_open = false;
    quint8 m_seq = 0;

    // 同步命令等待
    bool m_waiting = false;
    quint8 m_waitType = 0;
    quint8 m_waitSeq = 0;
    bool m_waitDone = false;
    QByteArray m_waitReply;

    Info m_info;
    QString m_timingText;

    // 发送流控：最多 m_window 帧在设备中，其余在上位机排队
    QQueue<CanFrame> m_txQueue;
    QHash<quint8, CanFrame> m_inflight;
    quint8 m_nextHandle = 1;
    int m_window = 8;

    quint32 m_lastTs = 0;
    quint64 m_tsHigh = 0;
    quint32 m_crcErrors = 0;
};
