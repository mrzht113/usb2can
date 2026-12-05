#pragma once

#include "candevice.h"

#include <QSerialPort>

// USB2CAN 串口设备，使用 SLCAN (Lawicel) ASCII 协议。
// CANFD 使用 CANable 2.0 等固件的扩展命令：Yn 设置数据域波特率，d/D/b/B 帧。
class SlcanDevice : public CanDevice
{
    Q_OBJECT
public:
    explicit SlcanDevice(QObject *parent = nullptr);
    ~SlcanDevice() override;

    QString name() const override { return QStringLiteral("USB2CAN(SLCAN)"); }
    bool open(const Config &cfg) override;
    void close() override;
    bool isOpen() const override { return m_port.isOpen(); }
    bool send(const CanFrame &frame) override;

    static int bitrateCode(int bitrate);
    static int dataBitrateCode(int bitrate);

private:
    void onReadyRead();
    bool parseLine(const QByteArray &line, CanFrame &frame) const;
    void writeCommand(const QByteArray &cmd);

    QSerialPort m_port;
    QByteArray m_buffer;
};
