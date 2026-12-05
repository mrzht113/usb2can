// CANopen 维护工具：NMT 静默 + CiA 302-3 SDO 升级
//
//   canopen_ota scan   [选项]                 扫描心跳，读每个节点的设备名/版本
//   canopen_ota info   --node N [选项]        读 0x1000/0x1008/0x100A/0x1018/0x1F56/0x1F57
//   canopen_ota update --node N --image app.bin [选项]
//                      静默其他节点 -> 进 bootloader -> 写 0x1F50 -> 校验 -> 启动 -> 恢复
//   canopen_ota spam   [--id 65C] [--data 4008...] [--count N]   诊断：连续发同一帧
//   canopen_ota marquee [--nodes 74,91,92] [--interval 150] [--seconds N]   RPDO 跑马灯
//
// 选项：
//   --device u2c2|slcan   设备类型（默认 u2c2）
//   --port <路径/COMx>    U2C v2 设备路径（空=第一个）或 SLCAN 串口名
//   --bitrate <n>         仲裁域波特率（默认 1000000）
//   --mute 74,75          升级前 NMT 静默这些节点（主站等）
//   --mute-stop           用 NMT Stop 而不是 Pre-operational
//   --no-restore          结束后不恢复被静默的节点
//   --quiet <ms>          静默后等待时间（默认 500）
//   --wait <ms>           scan 时监听心跳的时间（默认 1500）
#include "canopen_ota.h"
#include "candevice.h"
#include "sdo_client.h"
#ifdef HAVE_WINUSB
#include "u2c2device.h"
#endif
#ifdef HAVE_SERIALPORT
#include "slcandevice.h"
#endif

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <memory>

namespace {

void print(const QString &text)
{
    std::printf("%s\n", text.toLocal8Bit().constData());
    std::fflush(stdout);
}

void error(const QString &text)
{
    std::printf("错误: %s\n", text.toLocal8Bit().constData());
    std::fflush(stdout);
}

QString heartbeatText(quint8 state)
{
    switch (state & 0x7F) {
    case 0x00: return QStringLiteral("Boot-up");
    case 0x04: return QStringLiteral("Stopped");
    case 0x05: return QStringLiteral("Operational");
    case 0x7F: return QStringLiteral("Pre-operational");
    default: return QStringLiteral("0x%1").arg(state, 2, 16, QLatin1Char('0'));
    }
}

void pump(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

struct Options
{
    QString command;
    QString device = QStringLiteral("u2c2");
    QString port;
    int bitrate = 1000000;
    int node = 0;
    QString image;
    QVector<int> mute;
    bool muteStop = false;
    bool restore = true;
    int quietMs = 500;
    int waitMs = 1500;
    bool debug = false;
    quint32 spamId = 0x65C;
    QByteArray spamData = QByteArray::fromHex("4008100000000000");
    int spamCount = 1000;
    QVector<int> nodes;
    int intervalMs = 150;
    int seconds = 0;
    int bitOffset = 2;
};

bool parseNodeList(const QString &text, QVector<int> *nodes)
{
    for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int node = part.trimmed().toInt(&ok);
        if (!ok || node < 1 || node > 127)
            return false;
        nodes->append(node);
    }
    return true;
}

bool parse(const QStringList &args, Options *opt, QString *error)
{
    if (args.isEmpty()) {
        *error = QStringLiteral("缺少命令");
        return false;
    }
    opt->command = args.first();
    for (int i = 1; i < args.size(); ++i) {
        const QString a = args.at(i);
        auto value = [&](QString *out) {
            if (i + 1 >= args.size())
                return false;
            *out = args.at(++i);
            return true;
        };
        if (a == QLatin1String("--device")) {
            if (!value(&opt->device))
                return false;
        } else if (a == QLatin1String("--port")) {
            if (!value(&opt->port))
                return false;
        } else if (a == QLatin1String("--bitrate")) {
            QString v;
            if (!value(&v))
                return false;
            opt->bitrate = v.toInt();
        } else if (a == QLatin1String("--node")) {
            QString v;
            if (!value(&v))
                return false;
            opt->node = v.toInt();
        } else if (a == QLatin1String("--image")) {
            if (!value(&opt->image))
                return false;
        } else if (a == QLatin1String("--mute")) {
            QString v;
            if (!value(&v) || !parseNodeList(v, &opt->mute)) {
                *error = QStringLiteral("--mute 格式应为 74 或 74,75");
                return false;
            }
        } else if (a == QLatin1String("--mute-stop")) {
            opt->muteStop = true;
        } else if (a == QLatin1String("--no-restore")) {
            opt->restore = false;
        } else if (a == QLatin1String("--quiet")) {
            QString v;
            if (!value(&v))
                return false;
            opt->quietMs = v.toInt();
        } else if (a == QLatin1String("--wait")) {
            QString v;
            if (!value(&v))
                return false;
            opt->waitMs = v.toInt();
        } else if (a == QLatin1String("--debug")) {
            opt->debug = true;
        } else if (a == QLatin1String("--id")) {
            QString v;
            if (!value(&v))
                return false;
            opt->spamId = v.toUInt(nullptr, 16);
        } else if (a == QLatin1String("--data")) {
            QString v;
            if (!value(&v))
                return false;
            opt->spamData = QByteArray::fromHex(v.toLatin1());
        } else if (a == QLatin1String("--count")) {
            QString v;
            if (!value(&v))
                return false;
            opt->spamCount = v.toInt();
        } else if (a == QLatin1String("--nodes")) {
            QString v;
            if (!value(&v) || !parseNodeList(v, &opt->nodes)) {
                *error = QStringLiteral("--nodes 格式应为 74,91,92");
                return false;
            }
        } else if (a == QLatin1String("--interval")) {
            QString v;
            if (!value(&v))
                return false;
            opt->intervalMs = qMax(10, v.toInt());
        } else if (a == QLatin1String("--seconds")) {
            QString v;
            if (!value(&v))
                return false;
            opt->seconds = qMax(0, v.toInt());
        } else if (a == QLatin1String("--offset")) {
            QString v;
            if (!value(&v))
                return false;
            opt->bitOffset = v.toInt();
        } else {
            *error = QStringLiteral("未知参数 %1").arg(a);
            return false;
        }
    }
    return true;
}

std::unique_ptr<CanDevice> createDevice(const QString &type)
{
#ifdef HAVE_WINUSB
    if (type == QLatin1String("u2c2"))
        return std::make_unique<U2c2Device>();
#endif
#ifdef HAVE_SERIALPORT
    if (type == QLatin1String("slcan"))
        return std::make_unique<SlcanDevice>();
#endif
    (void)type;
    return nullptr;
}

void printInfo(const CanOpenInfo &info)
{
    print(QStringLiteral("节点        %1").arg(info.node));
    print(QStringLiteral("设备名      %1").arg(info.deviceName));
    print(QStringLiteral("固件版本    %1").arg(info.swVersion));
    print(QStringLiteral("设备类型    0x%1").arg(info.deviceType, 8, 16, QLatin1Char('0')));
    print(QStringLiteral("厂商/产品   0x%1 / 0x%2  版本 0x%3  序列号 0x%4")
              .arg(info.vendorId, 8, 16, QLatin1Char('0'))
              .arg(info.productCode, 8, 16, QLatin1Char('0'))
              .arg(info.revision, 8, 16, QLatin1Char('0'))
              .arg(info.serial, 8, 16, QLatin1Char('0')));
    if (info.hasOtaObjects) {
        print(QStringLiteral("镜像 CRC    0x%1").arg(info.storedCrc, 8, 16, QLatin1Char('0')));
        print(QStringLiteral("OTA 状态    %1").arg(CanOpenOta::statusText(info.otaStatus)));
    } else {
        print(QStringLiteral("OTA 对象    无（0x1F56/0x1F57 不可读）"));
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);

    Options opt;
    QString parseError;
    if (!parse(args, &opt, &parseError)) {
        error(parseError);
        print(QStringLiteral("用法: canopen_ota scan|info|update|marquee|spam [--node N] [--image app.bin] [--nodes 74,91,92] [--mute 74,75] [--device u2c2|slcan]"));
        return 2;
    }

    std::unique_ptr<CanDevice> device = createDevice(opt.device);
    if (!device) {
        error(QStringLiteral("这个构建不支持设备类型 %1").arg(opt.device));
        return 2;
    }

    CanDevice::Config cfg;
    cfg.port = opt.port;
    cfg.bitrate = opt.bitrate;
    cfg.mode = CanDevice::Normal;
    QString openError;
    QObject::connect(device.get(), &CanDevice::errorOccurred, [&](const QString &message) {
        error(message);
    });
    if (!device->open(cfg)) {
        error(QStringLiteral("打开设备失败"));
        return 1;
    }

    SdoClient sdo;
    int sendChannel = 0;
    sdo.setSender([&](const CanFrame &frame) {
        if (opt.debug)
            print(QStringLiteral("TX 0x%1 ch%2  %3")
                      .arg(frame.id, 3, 16, QLatin1Char('0'))
                      .arg(sendChannel)
                      .arg(QString::fromLatin1(frame.data.toHex(' '))));
        CanFrame f = frame;
        f.channel = sendChannel;
        return device->send(f);
    });

#ifdef HAVE_WINUSB
    if (auto *u2c = dynamic_cast<U2c2Device *>(device.get())) {
        print(QStringLiteral("设备: %1  通道数 %2")
                  .arg(u2c->info().serial)
                  .arg(u2c->info().channels));
    }
#endif

    QHash<int, quint8> heartbeats;
    QHash<int, int> heartbeatChannel;
    QObject::connect(device.get(), &CanDevice::framesReceived, [&](const QVector<CanFrame> &frames) {
        for (const CanFrame &f : frames) {
            if (opt.debug && !f.extended && (f.id & 0x780) >= 0x580 && (f.id & 0x780) <= 0x600) {
                print(QStringLiteral("RX 0x%1 ch%2  %3")
                          .arg(f.id, 3, 16, QLatin1Char('0'))
                          .arg(f.channel)
                          .arg(QString::fromLatin1(f.data.toHex(' '))));
            }
            if (!f.extended && (f.id & 0x780) == 0x700 && f.data.size() >= 1) {
                const int node = int(f.id & 0x7F);
                heartbeats.insert(node, quint8(f.data[0]));
                heartbeatChannel.insert(node, f.channel);
                if (opt.debug)
                    print(QStringLiteral("RX 心跳 节点 %1  ch%2  %3  %4")
                              .arg(node)
                              .arg(f.channel)
                              .arg(heartbeatText(quint8(f.data[0])))
                              .arg(f.tx ? QStringLiteral("板上节点") : QStringLiteral("外部节点")));
            }
            sdo.feed(f);
        }
    });

    QObject::connect(device.get(), &CanDevice::busStatusChanged, [&](const CanBusStatus &status) {
        if (opt.debug)
            print(QStringLiteral("总线: %1  TEC %2  REC %3  错误 %4  收 %5 发 %6")
                      .arg(status.stateText())
                      .arg(status.tec)
                      .arg(status.rec)
                      .arg(status.busErrors)
                      .arg(status.rxFrames)
                      .arg(status.txFrames));
    });

    auto nmt = [&](quint8 cmd, int node) {
        CanFrame f;
        f.id = 0x000;
        f.extended = false;
        f.channel = sendChannel;
        f.data = QByteArray(1, char(cmd));
        f.data.append(char(node & 0x7F));
        return device->send(f);
    };

    CanOpenOta ota(&sdo, nmt);
    int result = 0;

    // 非扫描命令先听 300 ms，拿到目标节点所在通道（多通道设备用）
    if (opt.command != QLatin1String("scan"))
        pump(300);

    if (opt.command == QLatin1String("scan")) {
        print(QStringLiteral("监听心跳 %1 ms（%2 bps）…").arg(opt.waitMs).arg(opt.bitrate));
        pump(opt.waitMs);
        QList<int> nodes = heartbeats.keys();
        std::sort(nodes.begin(), nodes.end());
        if (nodes.isEmpty()) {
            print(QStringLiteral("没有收到心跳"));
            result = 1;
        }
        for (int node : nodes) {
            sendChannel = heartbeatChannel.value(node, 0);
            sdo.setNode(node);
            sdo.setTimeoutMs(500);
            CanOpenInfo info;
            QString infoError;
            QString line = QStringLiteral("节点 %1  ch%2  %3").arg(node, 3).arg(heartbeatChannel.value(node, 0)).arg(heartbeatText(heartbeats.value(node)));
            if (ota.readInfo(&info, &infoError)) {
                line += QStringLiteral("  %1  SW %2  产品 0x%3")
                            .arg(info.deviceName, info.swVersion)
                            .arg(info.productCode, 8, 16, QLatin1Char('0'));
                if (info.deviceName.contains(QStringLiteral("_BL")))
                    line += QStringLiteral("  [bootloader]");
            } else {
                line += QStringLiteral("  （SDO 无应答）");
            }
            print(line);
        }
    } else if (opt.command == QLatin1String("info")) {
        if (opt.node < 1 || opt.node > 127) {
            error(QStringLiteral("--node 必须是 1..127"));
            device->close();
            return 2;
        }
        sdo.setNode(opt.node);
        sendChannel = heartbeatChannel.value(opt.node, 0);
        sdo.setTimeoutMs(1000);
        CanOpenInfo info;
        QString infoError;
        if (!ota.readInfo(&info, &infoError)) {
            error(infoError);
            result = 1;
        } else {
            printInfo(info);
        }
    } else if (opt.command == QLatin1String("update")) {
        if (opt.node < 1 || opt.node > 127 || opt.image.isEmpty()) {
            error(QStringLiteral("update 需要 --node N 和 --image 文件"));
            device->close();
            return 2;
        }
        QByteArray image;
        quint32 crc = 0;
        sendChannel = heartbeatChannel.value(opt.node, 0);
        QString imageError;
        if (!CanOpenOta::loadImage(opt.image, &image, &crc, &imageError)) {
            error(imageError);
            device->close();
            return 1;
        }
        print(QStringLiteral("镜像 %1：%2 字节，CRC32 0x%3")
                  .arg(opt.image)
                  .arg(image.size())
                  .arg(crc, 8, 16, QLatin1Char('0')));

        CanOpenUpdateParams params;
        params.node = opt.node;
        params.image = image;
        params.imageName = QFileInfo(opt.image).fileName();
        params.imageCrc = crc;
        params.muteNodes = opt.mute;
        params.muteStop = opt.muteStop;
        params.restore = opt.restore;
        params.quietMs = opt.quietMs;

        int lastPercent = -1;
        auto progress = [&](int percent, const QString &text) {
            if (percent != 100 && percent / 5 == lastPercent / 5)
                return;
            lastPercent = percent;
            print(QStringLiteral("[%1%] %2").arg(percent, 3).arg(text));
        };

        QString updateError;
        if (!ota.update(params, progress, &updateError)) {
            error(updateError);
            result = 1;
        }
        if (params.restore && !opt.mute.isEmpty()) {
            QString restoreError;
            if (!ota.restore(&restoreError))
                error(restoreError);
        }
        if (result == 0) {
            CanOpenInfo after;
            QString afterError;
            if (ota.readInfo(&after, &afterError))
                print(QStringLiteral("升级后：%1  %2").arg(after.deviceName, after.swVersion));
        }
    } else if (opt.command == QLatin1String("marquee")) {
        // 跑马灯：给每个节点发 RPDO1（0x200+ID），byte0 是 DO 位图，byte3=0 切到手动模式
        QVector<int> nodes = opt.nodes;
        if (nodes.isEmpty()) {
            pump(1000);   // 心跳周期 1 s，多等一会
            nodes = heartbeats.keys().toVector();
            std::sort(nodes.begin(), nodes.end());
        }
        if (nodes.isEmpty()) {
            error(QStringLiteral("没有发现节点"));
            result = 1;
        } else {
            QStringList names;
            for (int node : nodes)
                names << QString::number(node);
            print(QStringLiteral("跑马灯：节点 %1，间隔 %2 ms%3")
                      .arg(names.join(QLatin1Char(',')))
                      .arg(opt.intervalMs)
                      .arg(opt.seconds > 0 ? QStringLiteral("，%1 秒后停止").arg(opt.seconds)
                                           : QStringLiteral("，Ctrl+C 停止")));
            QElapsedTimer timer;
            timer.start();
            int step = 0;
            while (true) {
                for (int i = 0; i < nodes.size(); ++i) {
                    const int bit = (step + i * opt.bitOffset) % 8;
                    CanFrame f;
                    f.id = quint32(0x200 + nodes.at(i));
                    f.channel = sendChannel;
                    f.extended = false;
                    f.data = QByteArray(4, '\0');
                    f.data[0] = char(1 << bit);
                    device->send(f);
                }
                ++step;
                pump(opt.intervalMs);
                if (opt.seconds > 0 && timer.elapsed() >= qint64(opt.seconds) * 1000)
                    break;
                if (step % 40 == 0)
                    print(QStringLiteral("… %1 步").arg(step));
            }
            print(QStringLiteral("停止"));
        }
    } else if (opt.command == QLatin1String("spam")) {
        // 诊断用：连续发送同样的帧，用来观察目标端 CAN 收帧路径
        print(QStringLiteral("发送 %1 帧 ID 0x%2 …").arg(opt.spamCount).arg(opt.spamId, 3, 16, QLatin1Char('0')));
        int sent = 0;
        for (int i = 0; i < opt.spamCount; ++i) {
            CanFrame f;
            f.id = opt.spamId;
            f.extended = false;
            f.channel = sendChannel;
            f.data = opt.spamData;
            if (!device->send(f))
                break;
            ++sent;
            if ((i & 63) == 0)
                QCoreApplication::processEvents();
        }
        pump(300);
        print(QStringLiteral("已发送 %1 帧").arg(sent));
    } else {
        error(QStringLiteral("未知命令 %1").arg(opt.command));
        result = 2;
    }

    device->close();
    return result;
}
