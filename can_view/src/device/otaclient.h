#pragma once

#include <QByteArray>
#include <QString>

#include <functional>
#include <memory>

class WinUsbLink;

// U2C v2 固件升级：镜像写入设备下载区 -> 重启 -> bootloader 安装 -> 新固件试运行并确认
class OtaClient
{
public:
    struct Image
    {
        QByteArray data;       // 从槽 A 起始地址开始的二进制
        quint32 crc32 = 0;
        quint32 version = 0;   // 镜像中 app_info 的版本，找不到为 0
        QString name;
        QString build;
    };

    struct DeviceState
    {
        QString serial;
        quint16 fwVersion = 0;
        bool otaSupported = false;
        int state = 0;         // U2C2_OTA_*
        int result = 0;        // U2C2_OTA_RES_*
        int attempts = 0;
        quint32 bootloaderVersion = 0;
        quint32 slotSize = 0;
        quint32 writeUnit = 16;
        quint32 maxChunk = 0;
        quint32 storedVersion = 0;
    };

    using Progress = std::function<void(int percent, const QString &message)>;

    OtaClient();
    ~OtaClient();

    // .bin（从 0x08004000 开始）或 .hex
    static bool loadImage(const QString &path, Image *image, QString *error);
    static QString versionText(quint32 v) { return QStringLiteral("v%1.%2").arg(v >> 8).arg(v & 0xFF); }
    static QString stateText(int state);
    static QString resultText(int result);

    bool open(const QString &serial, QString *error); // 空串 = 第一个设备
    void close();
    bool readState(DeviceState *st, QString *error);

    bool upload(const Image &image, const Progress &progress, QString *error);
    bool reboot(QString *error);
    bool confirm(QString *error);

    // 重启后等待同一序列号的设备重新出现并可以通信
    bool waitForDevice(const QString &serial, int timeoutMs, QString *error);

    // 完整流程：上传、重启、等待、检查新版本与确认
    bool update(const Image &image, const Progress &progress, QString *error);

private:
    std::unique_ptr<WinUsbLink> m_link;
    QString m_serial;
};
