#pragma once

#include <QByteArray>
#include <QObject>

// 与设备之间的字节流通道。现在是 USB CDC 虚拟串口；
// 以后换成 WinUSB/libusb 批量端点时，只需再实现一个子类，协议层不变。
class ByteTransport : public QObject
{
    Q_OBJECT
public:
    explicit ByteTransport(QObject *parent = nullptr) : QObject(parent) {}
    ~ByteTransport() override = default;

    virtual bool open(QString *error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual bool write(const QByteArray &data) = 0;
    // 同步等待数据（用于命令应答），到达的数据仍通过 dataReceived 发出
    virtual bool waitForData(int timeoutMs) = 0;
    virtual void discardInput() = 0;

signals:
    void dataReceived(const QByteArray &data);
    void errorOccurred(const QString &message);
    // 通道已不可用（设备拔出），之后需要重新打开
    void lost(const QString &reason);
};
