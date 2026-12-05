// U2C v2 固件升级命令行工具
//   u2c_ota info                    设备与升级状态
//   u2c_ota image <app.bin|app.hex> 查看镜像版本、大小、CRC
//   u2c_ota flash <file>            上传 -> 重启 -> 等待 -> 确认（完整升级）
//   u2c_ota upload <file>           只上传并标记待安装，不重启
//   u2c_ota reboot | confirm
//   u2c_ota wait [秒]               等待设备重新连接并显示状态
#include "otaclient.h"

#include <QCoreApplication>
#include <QStringList>

#include <cstdio>

static void print(const QString &s)
{
    std::printf("%s\n", s.toLocal8Bit().constData());
    std::fflush(stdout);
}

static void printState(OtaClient &ota)
{
    OtaClient::DeviceState st;
    QString error;
    if (!ota.readState(&st, &error)) {
        print(QStringLiteral("读取状态失败: %1").arg(error));
        return;
    }
    print(QStringLiteral("序列号      %1").arg(st.serial));
    print(QStringLiteral("运行固件    %1").arg(OtaClient::versionText(st.fwVersion)));
    if (!st.otaSupported) {
        print(QStringLiteral("OTA         不支持"));
        return;
    }
    print(QStringLiteral("bootloader  %1").arg(st.bootloaderVersion ? OtaClient::versionText(st.bootloaderVersion) : QStringLiteral("未安装")));
    print(QStringLiteral("升级状态    %1").arg(OtaClient::stateText(st.state)));
    print(QStringLiteral("上次结果    %1").arg(OtaClient::resultText(st.result)));
    print(QStringLiteral("试运行次数  %1").arg(st.attempts));
    print(QStringLiteral("下载区固件  %1").arg(st.storedVersion ? OtaClient::versionText(st.storedVersion) : QStringLiteral("-")));
    print(QStringLiteral("升级区容量  %1 字节，每次写 %2 字节").arg(st.slotSize).arg(st.maxChunk));
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    const QString cmd = args.value(0);
    OtaClient ota;
    QString error;

    if (cmd == QLatin1String("image")) {
        OtaClient::Image img;
        if (!OtaClient::loadImage(args.value(1), &img, &error)) {
            print(error);
            return 1;
        }
        print(QStringLiteral("%1  %2  %3 字节  CRC32 %4  构建 %5").arg(img.name, OtaClient::versionText(img.version))
                  .arg(img.data.size()).arg(img.crc32, 8, 16, QLatin1Char('0')).arg(img.build));
        return 0;
    }

    if (cmd == QLatin1String("wait")) {
        if (!ota.waitForDevice(QString(), args.value(1, QStringLiteral("20")).toInt() * 1000, &error)) {
            print(error);
            return 1;
        }
        printState(ota);
        return 0;
    }

    if (!ota.open(QString(), &error)) {
        print(error);
        return 1;
    }

    if (cmd == QLatin1String("info") || cmd.isEmpty()) {
        printState(ota);
        return 0;
    }
    if (cmd == QLatin1String("reboot"))
        return ota.reboot(&error) ? 0 : 1;
    if (cmd == QLatin1String("confirm")) {
        if (!ota.confirm(&error)) {
            print(error);
            return 1;
        }
        printState(ota);
        return 0;
    }

    if (cmd == QLatin1String("flash") || cmd == QLatin1String("upload")) {
        OtaClient::Image img;
        if (!OtaClient::loadImage(args.value(1), &img, &error)) {
            print(error);
            return 1;
        }
        print(QStringLiteral("镜像 %1 %2，%3 字节，CRC32 %4").arg(img.name, OtaClient::versionText(img.version))
                  .arg(img.data.size()).arg(img.crc32, 8, 16, QLatin1Char('0')));
        int lastPercent = -1;
        auto progress = [&](int percent, const QString &msg) {
            if (percent / 10 != lastPercent / 10 || percent >= 90) {
                print(QStringLiteral("[%1%] %2").arg(percent, 3).arg(msg));
                lastPercent = percent;
            }
        };
        const bool ok = cmd == QLatin1String("flash") ? ota.update(img, progress, &error) : ota.upload(img, progress, &error);
        if (!ok) {
            print(QStringLiteral("失败: %1").arg(error));
            return 1;
        }
        printState(ota);
        return 0;
    }

    print(QStringLiteral("用法: u2c_ota info | image <文件> | flash <文件> | upload <文件> | reboot | confirm | wait [秒]"));
    return 2;
}
