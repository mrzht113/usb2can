#pragma once

// 写协议解析器常用的小工具：小端取数、十六进制文本、字节段高亮。
// 所有函数都是 inline，插件不需要额外链接库。

#include "canplugin.h"

#include <QByteArray>
#include <QColor>
#include <QString>

namespace CanPluginUtil {

// 各协议解析器共用的标签颜色
namespace Colors {
inline const QColor Blue(0x1E, 0x6F, 0xD9);
inline const QColor Orange(0xD9, 0x7A, 0x1E);
inline const QColor Green(0x2E, 0x9E, 0x5B);
inline const QColor Purple(0x8E, 0x44, 0xAD);
inline const QColor Red(0xD0, 0x30, 0x30);
inline const QColor Teal(0x13, 0x9C, 0x9C);
inline const QColor Gray(0x7A, 0x82, 0x8C);
inline const QColor Brown(0xA0, 0x60, 0x2D);
} // namespace Colors

// 小端 16 / 32 位整数；越界返回 0，解析器不用自己检查长度
inline quint32 u16le(const QByteArray &d, int off)
{
    if (off < 0 || off + 2 > d.size())
        return 0;
    return quint8(d[off]) | (quint32(quint8(d[off + 1])) << 8);
}

inline quint32 u32le(const QByteArray &d, int off)
{
    if (off < 0 || off + 4 > d.size())
        return 0;
    return u16le(d, off) | (u16le(d, off + 2) << 16);
}

// 0x001F 这样的大写十六进制，固定宽度
inline QString hex(quint32 v, int width)
{
    return QStringLiteral("0x") + QString::number(v, 16).rightJustified(width, QLatin1Char('0')).toUpper();
}

// "2B 40 60" 形式的字节串
inline QString bytesHex(const QByteArray &d, int off, int len)
{
    if (off < 0 || off >= d.size())
        return QString();
    return QString::fromLatin1(d.mid(off, qMax(0, len)).toHex(' ').toUpper());
}

// 标出一段字节：数据列会上色，同时把“字节 1-2  索引: 60 20”写进悬停提示
inline void addSpan(DecodeResult &r, const QByteArray &d, int start, int len, const QColor &c, const QString &label)
{
    len = qMin(len, int(d.size()) - start);
    if (start < 0 || len <= 0)
        return;
    r.dataSpans.append({start, len, c, label});
    r.details << QStringLiteral("字节 %1%2  %3: %4")
                     .arg(start)
                     .arg(len > 1 ? QStringLiteral("-%1").arg(start + len - 1) : QString())
                     .arg(label, bytesHex(d, start, len));
}

// Cyphal / DroneCAN 共用的尾字节
struct TailByte
{
    bool sot = false;
    bool eot = false;
    bool toggle = false;
    int tid = 0;
};

inline TailByte tailOf(const QByteArray &d)
{
    TailByte t;
    if (d.isEmpty())
        return t;
    const quint8 v = quint8(d[d.size() - 1]);
    t.sot = v & 0x80;
    t.eot = v & 0x40;
    t.toggle = v & 0x20;
    t.tid = v & 0x1F;
    return t;
}

inline QString tailText(const TailByte &t)
{
    QString kind;
    if (t.sot && t.eot)
        kind = QStringLiteral("单帧");
    else if (t.sot)
        kind = QStringLiteral("首帧");
    else if (t.eot)
        kind = QStringLiteral("尾帧");
    else
        kind = QStringLiteral("中间帧");
    return QStringLiteral("%1 TID=%2").arg(kind).arg(t.tid);
}

} // namespace CanPluginUtil
