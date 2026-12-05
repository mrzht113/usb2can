#pragma once

#include "canframe.h"

#include <QSqlDatabase>
#include <QString>

// 报文录制文件（.canrec）：一个 SQLite 数据库。
//
//   meta(key, value)      format=canview-rec、version、created、channels、结束时写 frames / duration_us
//   frames(seq, rec_us, sys_ms, channel, dir, can_id, flags, data, err)
//     seq     到达顺序，回放按它的顺序输出
//     rec_us  录制时间轴（微秒，从开始录制算起）：各通道的设备时间戳对齐到上位机时钟，
//             帧间隔保留设备的精度，不同设备的帧也能按时间交错
//     sys_ms  上位机收到的时间（毫秒，Unix 时间）
//     dir     0 接收 1 发送
//     flags   RecordFile::Flag
//     err     总线错误帧的信息，见 packError()
//
// 用 SQLite 命令行或 DB Browser 就能直接查询，例如
//   SELECT printf('%X', can_id), count(*) FROM frames GROUP BY can_id;
namespace RecordFile {

constexpr int kVersion = 1;
inline QString suffix() { return QStringLiteral("canrec"); }
inline QString filter() { return QStringLiteral("CAN 录制文件 (*.canrec);;所有文件 (*)"); }

enum Flag : quint32 {
    Ext = 0x01,
    Rtr = 0x02,
    Fd = 0x04,
    Brs = 0x08,
    Error = 0x10,     // 发送失败或错误帧
    BusError = 0x20,  // 总线错误帧（err 列有效）
};

// 默认的录制目录：我的文档\CAN View 录制
QString defaultDir();
QString newFileName();

bool createSchema(QSqlDatabase &db, QString *error);
bool setMeta(QSqlDatabase &db, const QString &key, const QString &value);
QString meta(QSqlDatabase &db, const QString &key);

quint32 packFlags(const CanFrame &f);
// errorCode | errorFlags << 8 | errorState << 16 | tec << 24 | rec << 32 | errorCount << 40
quint64 packError(const CanFrame &f);
void unpack(CanFrame &f, quint32 flags, quint64 err);

QString durationText(qint64 us);

} // namespace RecordFile
