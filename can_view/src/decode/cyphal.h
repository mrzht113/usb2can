#pragma once

#include "canframe.h"

#include <QVector>

// Cyphal/CAN v1.0 发送端编码（与 libcanard v3 相同的帧格式）
namespace Cyphal {

enum Priority { Exceptional, Immediate, Fast, High, Nominal, Low, Slow, Optional };

constexpr int HeartbeatSubject = 7509;   // uavcan.node.Heartbeat.1.0

// 传输 CRC：CRC-16/CCITT-FALSE（多项式 0x1021，初值 0xFFFF）
quint16 crc16(const QByteArray &data);

// 消息帧的 29 位 CAN ID：优先级[28:26] 服务=0[25] 匿名=0[24] 保留 0[23] 保留 1[22:21] 主题[20:8] 保留 0[7] 源节点[6:0]
quint32 messageId(int priority, int subject, int sourceNode);

// 把一次传输切成 CAN 帧：
//   单帧：载荷 + 尾字节；CAN FD 在尾字节前补 0 到合法帧长
//   多帧：除最后一帧外都装满 MTU-1 字节；载荷后（CAN FD 先补 0）附大端 CRC-16，CRC 覆盖载荷与填充；
//        翻转位首帧为 1，逐帧交替
// transferId 取低 5 位；fd 为真时 MTU 64，否则 8
QVector<CanFrame> encodeTransfer(quint32 canId, const QByteArray &payload, int transferId, bool fd, bool brs);

// uavcan.node.Heartbeat.1.0：uint32 uptime、Health(uint2)、Mode(uint3)、uint8 厂商状态，共 7 字节
QByteArray heartbeat(quint32 uptimeS, int health, int mode, quint8 vendorStatus);

} // namespace Cyphal
