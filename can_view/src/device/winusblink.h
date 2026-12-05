#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>

// WinUSB 访问：控制传输同步完成；批量 IN 由读线程同时挂多个异步请求，
// 设备永远有地方可写。以后换 libusb（Linux/macOS）只需再实现一个同样接口的类。
class WinUsbLink : public QObject
{
    Q_OBJECT
public:
    struct DeviceEntry
    {
        QString path;
        QString serial;
    };

    // 按接口 GUID（如 "{6E1B...}"）列出已连接的设备
    static QList<DeviceEntry> enumerate(const QString &interfaceGuid);

    explicit WinUsbLink(QObject *parent = nullptr);
    ~WinUsbLink() override;

    bool open(const QString &path, quint8 epIn, quint8 epOut, QString *error);
    void close();
    bool isOpen() const { return m_winusb != nullptr; }

    // bmRequestType 0xC1 / 0x41（厂商请求，接收者为接口 0）
    bool controlIn(quint8 request, quint16 value, QByteArray *data, int maxLen, QString *error);
    bool controlOut(quint8 request, quint16 value, const QByteArray &data, QString *error);

    bool writeBulk(const QByteArray &data, QString *error);

    // 启动读线程：每个完成的批量 IN 传输发一次 transferReceived
    void startReading(int transferSize, int outstanding);
    void stopReading();

signals:
    void transferReceived(const QByteArray &data);
    void readError(const QString &message);

private:
    void readLoop(int transferSize, int outstanding);

    void *m_file = nullptr;   // HANDLE
    void *m_winusb = nullptr; // WINUSB_INTERFACE_HANDLE
    quint8 m_epIn = 0;
    quint8 m_epOut = 0;
    QThread *m_reader = nullptr;
    std::atomic<bool> m_stop{false};
};
