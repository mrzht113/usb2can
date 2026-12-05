#include "sdo_client.h"

#include <QEventLoop>
#include <QTimer>

#include <cstring>

namespace {

quint32 u32le(const QByteArray &d, int off)
{
    if (off < 0 || off + 4 > d.size())
        return 0;
    return quint32(quint8(d[off])) | (quint32(quint8(d[off + 1])) << 8)
         | (quint32(quint8(d[off + 2])) << 16) | (quint32(quint8(d[off + 3])) << 24);
}

void putU32(QByteArray *d, quint32 v)
{
    d->resize(4);
    (*d)[0] = char(v & 0xFF);
    (*d)[1] = char((v >> 8) & 0xFF);
    (*d)[2] = char((v >> 16) & 0xFF);
    (*d)[3] = char((v >> 24) & 0xFF);
}

} // namespace

void SdoClient::feed(const CanFrame &frame)
{
    if (frame.extended || frame.id != quint32(0x580 + m_node))
        return;
    m_response = frame.data;
    m_hasResponse = true;
    auto *loop = static_cast<QEventLoop *>(m_loop);
    if (loop && loop->isRunning())
        loop->quit();
}

bool SdoClient::waitResponse(QByteArray *response, int timeoutMs, QString *error)
{
    m_response.clear();
    m_hasResponse = false;

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    m_loop = &loop;
    timer.start(timeoutMs);
    loop.exec();
    m_loop = nullptr;

    if (!m_hasResponse) {
        *error = QStringLiteral("SDO 超时（%1 ms，节点 %2）").arg(timeoutMs).arg(m_node);
        return false;
    }
    *response = m_response;
    return true;
}

bool SdoClient::abortIfAny(const QByteArray &response, QString *error)
{
    if (response.isEmpty() || (quint8(response[0]) >> 5) != 4)
        return false;
    m_abortCode = response.size() >= 8 ? u32le(response, 4) : 0;
    *error = QStringLiteral("SDO 中止 0x%1：%2")
                 .arg(m_abortCode, 8, 16, QLatin1Char('0'))
                 .arg(abortText(m_abortCode));
    return true;
}

bool SdoClient::exchange(const QByteArray &request, QByteArray *response, QString *error, int timeoutMs)
{
    if (!m_send) {
        *error = QStringLiteral("没有发送通道");
        return false;
    }
    CanFrame f;
    f.id = quint32(0x600 + m_node);
    f.extended = false;
    f.data = request;
    if (!m_send(f)) {
        *error = QStringLiteral("发送 SDO 帧失败");
        return false;
    }
    return waitResponse(response, timeoutMs > 0 ? timeoutMs : m_timeoutMs, error);
}

bool SdoClient::read(quint16 index, quint8 sub, QByteArray *data, QString *error)
{
    QByteArray req(8, '\0');
    req[0] = char(0x40); // 上传请求
    req[1] = char(index & 0xFF);
    req[2] = char(index >> 8);
    req[3] = char(sub);

    QByteArray resp;
    if (!exchange(req, &resp, error))
        return false;
    if (abortIfAny(resp, error))
        return false;

    const quint8 cmd = quint8(resp[0]);
    if ((cmd >> 5) != 2) {
        *error = QStringLiteral("SDO 应答命令字异常：0x%1").arg(cmd, 2, 16, QLatin1Char('0'));
        return false;
    }

    if (cmd & 0x02) { // 快速传输
        const int unused = (cmd >> 2) & 0x03;
        *data = resp.mid(4, 4 - unused);
        return true;
    }

    // 分段上传
    const quint32 total = u32le(resp, 4);
    QByteArray out;
    int toggle = 0;
    while (true) {
        QByteArray segReq(8, '\0');
        segReq[0] = char(0x60 | (toggle << 4)); // 段上传请求
        QByteArray segResp;
        if (!exchange(segReq, &segResp, error))
            return false;
        if (abortIfAny(segResp, error))
            return false;
        const quint8 cs = quint8(segResp[0]) >> 5;
        if (cs != 0) {
            *error = QStringLiteral("SDO 段应答命令字异常");
            return false;
        }
        const int unused = (quint8(segResp[0]) >> 1) & 0x07;
        if (((quint8(segResp[0]) >> 4) & 0x01) != toggle) {
            *error = QStringLiteral("SDO 段翻转位不匹配");
            return false;
        }
        out += segResp.mid(1, 7 - unused);
        toggle ^= 1;
        if (unused > 0)
            break;
        if (quint32(out.size()) >= total)
            break; // 防御：长度已够
    }
    if (quint32(out.size()) != total) {
        *error = QStringLiteral("SDO 分段长度不符：收到 %1，声明 %2")
                     .arg(out.size())
                     .arg(total);
        return false;
    }
    *data = out;
    return true;
}

bool SdoClient::write(quint16 index, quint8 sub, const QByteArray &data, QString *error,
                      const Progress &progress)
{
    if (data.size() <= 4) {
        QByteArray req(8, '\0');
        const quint8 n = quint8(4 - data.size());
        req[0] = char(0x23 | (n << 2)); // 快速下载，e=1 s=1
        req[1] = char(index & 0xFF);
        req[2] = char(index >> 8);
        req[3] = char(sub);
        for (int i = 0; i < data.size(); ++i)
            req[4 + i] = data[i];

        QByteArray resp;
        if (!exchange(req, &resp, error))
            return false;
        if (abortIfAny(resp, error))
            return false;
        if ((quint8(resp[0]) >> 5) != 3) {
            *error = QStringLiteral("SDO 写应答命令字异常");
            return false;
        }
        if (progress)
            progress(data.size(), data.size());
        return true;
    }

    // 分段下载
    QByteArray init(8, '\0');
    init[0] = char(0x21); // 下载初始化，e=0 s=1
    init[1] = char(index & 0xFF);
    init[2] = char(index >> 8);
    init[3] = char(sub);
    QByteArray size;
    putU32(&size, quint32(data.size()));
    for (int i = 0; i < 4; ++i)
        init[4 + i] = size[i];

    QByteArray resp;
    if (!exchange(init, &resp, error))
        return false;
    if (abortIfAny(resp, error))
        return false;
    if ((quint8(resp[0]) >> 5) != 3) {
        *error = QStringLiteral("SDO 下载初始化应答异常");
        return false;
    }

    int offset = 0;
    int toggle = 0;
    while (true) {
        const int chunk = qMin(7, data.size() - offset);
        const int unused = 7 - chunk;
        const bool last = (offset + chunk >= data.size());
        QByteArray req(8, '\0');
        // 段命令：bit0 c=1 表示最后一段，bit3..1 未用字节数，bit5..4 翻转位
        req[0] = char((toggle << 4) | (unused << 1) | (last ? 1 : 0));
        std::memcpy(req.data() + 1, data.constData() + offset, size_t(chunk));
        if (!exchange(req, &resp, error))
            return false;
        if (abortIfAny(resp, error))
            return false;
        if ((quint8(resp[0]) >> 5) != 1) {
            *error = QStringLiteral("SDO 段下载应答异常");
            return false;
        }
        offset += chunk;
        toggle ^= 1;
        if (progress)
            progress(offset, data.size());
        if (last)
            break;
    }
    return true;
}

QString SdoClient::abortText(quint32 code)
{
    switch (code) {
    case 0x05030000: return QStringLiteral("翻转位未交替");
    case 0x05040000: return QStringLiteral("SDO 协议超时");
    case 0x05040001: return QStringLiteral("命令字无效");
    case 0x05040005: return QStringLiteral("内存不足");
    case 0x06010000: return QStringLiteral("不支持该访问（可能是 Debug 固件，没有 bootloader）");
    case 0x06010001: return QStringLiteral("只写对象");
    case 0x06010002: return QStringLiteral("只读对象");
    case 0x06020000: return QStringLiteral("对象字典中没有该对象");
    case 0x06040041: return QStringLiteral("对象不能映射到 PDO");
    case 0x06060000: return QStringLiteral("硬件错误");
    case 0x06070010: return QStringLiteral("数据类型/长度不匹配");
    case 0x06090011: return QStringLiteral("子索引不存在");
    case 0x06090030: return QStringLiteral("数值超出范围");
    case 0x08000000: return QStringLiteral("一般错误");
    case 0x08000020: return QStringLiteral("数据无法传输或保存");
    case 0x08000021: return QStringLiteral("本地控制导致无法传输");
    case 0x08000022: return QStringLiteral("设备状态不允许");
    default: return QStringLiteral("未知中止码");
    }
}
