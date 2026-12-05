#pragma once

#include "sdo_client.h"

#include <QByteArray>
#include <QString>
#include <QVector>

#include <functional>

// 一个 CANopen 节点读到的身份信息
struct CanOpenInfo
{
    int node = 0;
    bool valid = false;          // 至少读到了设备名
    quint32 deviceType = 0;      // 0x1000
    QString deviceName;          // 0x1008
    QString swVersion;           // 0x100A
    quint32 vendorId = 0;        // 0x1018:01
    quint32 productCode = 0;     // 0x1018:02
    quint32 revision = 0;        // 0x1018:03
    quint32 serial = 0;          // 0x1018:04
    quint32 storedCrc = 0;       // 0x1F56:01（bootloader 才有）
    quint32 otaStatus = 0;       // 0x1F57:01
    bool hasOtaObjects = false;
};

struct CanOpenUpdateParams
{
    int node = 0;
    QByteArray image;            // 从 app 起始地址开始的 .bin
    QString imageName;           // 仅用于日志
    quint32 imageCrc = 0;
    QVector<int> muteNodes;      // 升级前静默的主站/其他节点（NMT pre-op 或 stop）
    bool muteStop = false;       // true: NMT Stop；false: NMT Pre-operational
    bool restore = true;         // 结束后恢复被静默的节点
    int quietMs = 500;           // 静默后等待总线安静的时间
};

// CiA 302-3 固件升级流程（面向 GD32 从站那套 0x1F50/0x1F51 语义）：
//   静默其他节点 -> 读身份 -> 0x1F51=0 进 bootloader -> 分段写 0x1F50 -> 读 0x1F56 校验
//   -> 0x1F51=1 启动新固件 -> 等 app 起来 -> 恢复被静默的节点
class CanOpenOta
{
public:
    using Progress = std::function<void(int percent, const QString &text)>;
    // NMT 发送：cmd（0x01 启动 / 0x02 停止 / 0x80 预运行），node（0 = 全部）
    using NmtSender = std::function<bool(quint8 cmd, int node)>;

    CanOpenOta(SdoClient *sdo, NmtSender nmt);

    // 读 0x1000 / 0x1008 / 0x100A / 0x1018 / 0x1F56 / 0x1F57；单个对象失败不影响其它
    bool readInfo(CanOpenInfo *info, QString *error);

    bool update(const CanOpenUpdateParams &params, const Progress &progress, QString *error);

    // 恢复 update 里被静默的节点（失败也会调用，保证主站能回来）
    bool restore(QString *error);

    // 载入 .bin：校验向量表（SP/PC）、大小、计算 CRC32
    static bool loadImage(const QString &path, QByteArray *data, quint32 *crc32, QString *error);
    static QString statusText(quint32 status);

private:
    bool readU32(quint16 index, quint8 sub, quint32 *value, QString *error);
    bool readString(quint16 index, quint8 sub, QString *value, QString *error);
    bool waitForName(const QString &part, int timeoutMs, CanOpenInfo *info, QString *error);
    static void pump(int ms);

    SdoClient *m_sdo;
    NmtSender m_nmt;
    QVector<int> m_muted;
};
