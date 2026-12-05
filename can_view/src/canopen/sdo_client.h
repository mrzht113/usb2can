#pragma once

#include "canframe.h"

#include <QByteArray>
#include <QString>

#include <functional>

// CANopen SDO 客户端（CiA 301）：
//   快速传输（≤4 字节）、分段上传 / 下载；阻塞式接口，内部用嵌套事件循环等应答。
//   只在界面线程用；同一时刻一个节点只能有一个 SDO 客户端。
class SdoClient
{
public:
    // 发送一帧（由调用方接到 CanDevice::send），返回是否进入发送队列
    using Sender = std::function<bool(const CanFrame &)>;
    // 分段下载进度：已发字节 / 总字节
    using Progress = std::function<void(int sent, int total)>;

    void setNode(int node) { m_node = node; }
    int node() const { return m_node; }
    void setSender(Sender sender) { m_send = std::move(sender); }
    void setTimeoutMs(int ms) { m_timeoutMs = qMax(50, ms); }

    // 收到一帧（由调用方接到 CanDevice::framesReceived）
    void feed(const CanFrame &frame);

    // 读对象：长度 >4 时自动分段上传
    bool read(quint16 index, quint8 sub, QByteArray *data, QString *error);
    // 写对象：长度 >4（或 Domain）时自动分段下载
    bool write(quint16 index, quint8 sub, const QByteArray &data, QString *error,
               const Progress &progress = nullptr);

    quint32 lastAbortCode() const { return m_abortCode; }
    static QString abortText(quint32 code);

private:
    bool exchange(const QByteArray &request, QByteArray *response, QString *error, int timeoutMs = 0);
    bool waitResponse(QByteArray *response, int timeoutMs, QString *error);
    bool abortIfAny(const QByteArray &response, QString *error);

    int m_node = 0;
    int m_timeoutMs = 1000;
    Sender m_send;
    QByteArray m_response;
    bool m_hasResponse = false;
    void *m_loop = nullptr; // QEventLoop*
    quint32 m_abortCode = 0;
};
