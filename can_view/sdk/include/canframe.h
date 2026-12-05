#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QMetaType>
#include <QStringList>

// 一帧 CAN / CAN FD 报文。主程序和插件都只用这个结构，改动它会破坏插件 ABI。
struct CanFrame
{
    quint32 id = 0;
    bool extended = false;
    bool remote = false;
    bool fd = false;
    bool brs = false;
    bool error = false;      // 发送失败，或总线错误帧（busError）
    // 总线错误帧（U2C v2 BUS_ERROR 记录）：控制器检测到的协议错误，挨得近的几次合并成一条
    bool busError = false;
    quint8 errorCode = 0;    // 1 填充 2 格式 3 应答 4 位1 5 位0 6 CRC
    quint8 errorFlags = 0;   // U2C2_BUSERR_*：1 发送 2 接收 4 数据段 8 多种错误 16 有遗漏
    quint8 errorState = 0;   // 错误后的总线状态 U2C_BUS_*
    quint8 tec = 0;
    quint8 rec = 0;
    quint32 errorCount = 0;  // 这条合并了几次错误
    QByteArray data;
    quint64 timestampUs = 0; // 设备时间标识（打开设备后的微秒数）
    QDateTime sysTime;       // 上位机系统时间
    int channel = 0;
    bool tx = false;
};

Q_DECLARE_METATYPE(CanFrame)

namespace CanUtil {

inline int dlcToLen(int dlc)
{
    static const int table[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};
    return table[qBound(0, dlc, 15)];
}

inline int lenToDlc(int len)
{
    for (int dlc = 0; dlc < 16; ++dlc)
        if (dlcToLen(dlc) >= len)
            return dlc;
    return 15;
}

// CAN FD 的数据长度只能是 0-8,12,16,20,24,32,48,64
inline int roundUpFdLen(int len) { return dlcToLen(lenToDlc(len)); }

inline QString dataToHex(const QByteArray &data)
{
    return QString::fromLatin1(data.toHex(' ').toUpper());
}

inline QString busErrorName(int code)
{
    static const char *names[] = {"未知错误", "填充错误", "格式错误", "应答错误", "位1错误", "位0错误", "CRC错误"};
    return QString::fromUtf8(names[qBound(0, code, 6)]);
}

// 总线错误帧的说明，显示在数据列
inline QString busErrorText(const CanFrame &f)
{
    static const char *states[] = {"停止", "主动错误", "错误警告", "被动错误", "总线关闭"};
    QString s = busErrorName(f.errorCode);
    if (f.errorFlags & 0x08)
        s += QStringLiteral("等");
    if (f.errorCount > 1)
        s += QStringLiteral(" ×%1").arg(f.errorCount);
    QStringList where;
    if (f.errorFlags & 0x01)
        where << QStringLiteral("发送时");
    if (f.errorFlags & 0x02)
        where << QStringLiteral("接收时");
    if (f.errorFlags & 0x04)
        where << QStringLiteral("数据段");
    if (!where.isEmpty())
        s += QStringLiteral("（%1）").arg(where.join(QStringLiteral("，")));
    s += QStringLiteral("  TEC %1 REC %2 %3").arg(f.tec).arg(f.rec).arg(QString::fromUtf8(states[qMin<int>(f.errorState, 4)]));
    if (f.errorFlags & 0x10)
        s += QStringLiteral("  （错误太密，计数有遗漏）");
    return s;
}

inline QString idToHex(quint32 id, bool extended)
{
    return QStringLiteral("0x") + QString::number(id, 16).rightJustified(extended ? 8 : 3, QLatin1Char('0')).toUpper();
}

} // namespace CanUtil
