#include "cyphal.h"

namespace Cyphal {

quint16 crc16(const QByteArray &data)
{
    quint16 crc = 0xFFFF;
    for (char c : data) {
        crc ^= quint16(quint8(c)) << 8;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

quint32 messageId(int priority, int subject, int sourceNode)
{
    return (quint32(priority & 7) << 26) | (3u << 21) | (quint32(subject & 0x1FFF) << 8) | quint32(sourceNode & 0x7F);
}

QVector<CanFrame> encodeTransfer(quint32 canId, const QByteArray &payload, int transferId, bool fd, bool brs)
{
    const int cap = (fd ? 64 : 8) - 1;   // 每帧除尾字节外的容量
    const quint8 tid = quint8(transferId & 0x1F);
    QVector<CanFrame> out;
    auto emitFrame = [&](QByteArray data, quint8 tail) {
        CanFrame f;
        f.id = canId;
        f.extended = true;
        f.fd = fd;
        f.brs = fd && brs;
        data.append(char(tail));
        f.data = data;
        out.append(f);
    };

    if (payload.size() <= cap) {
        QByteArray d = payload;
        if (fd)
            d.append(QByteArray(CanUtil::roundUpFdLen(d.size() + 1) - 1 - d.size(), '\0'));
        emitFrame(d, quint8(0x80 | 0x40 | 0x20 | tid));
        return out;
    }

    QByteArray buf = payload;
    if (fd) {
        // 最后一帧 = 剩余载荷 + 填充 + CRC(2) + 尾字节，补到合法帧长；填充在 CRC 之前
        const int total = buf.size() + 2;
        const int frames = (total + cap - 1) / cap;
        const int lastLen = total - (frames - 1) * cap + 1;
        buf.append(QByteArray(CanUtil::roundUpFdLen(lastLen) - lastLen, '\0'));
    }
    const quint16 crc = crc16(buf);
    buf.append(char(crc >> 8));
    buf.append(char(crc & 0xFF));

    bool toggle = true;
    for (int off = 0; off < buf.size(); off += cap) {
        const quint8 tail = quint8((off == 0 ? 0x80 : 0) | (off + cap >= buf.size() ? 0x40 : 0) | (toggle ? 0x20 : 0) | tid);
        emitFrame(buf.mid(off, cap), tail);
        toggle = !toggle;
    }
    return out;
}

QByteArray heartbeat(quint32 uptimeS, int health, int mode, quint8 vendorStatus)
{
    QByteArray d(7, '\0');
    d[0] = char(uptimeS);
    d[1] = char(uptimeS >> 8);
    d[2] = char(uptimeS >> 16);
    d[3] = char(uptimeS >> 24);
    d[4] = char(health & 3);   // 嵌套的复合类型按字节对齐
    d[5] = char(mode & 7);
    d[6] = char(vendorStatus);
    return d;
}

} // namespace Cyphal
