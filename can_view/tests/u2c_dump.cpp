// U2C v2 抓包 + Cyphal 解码（命令行）
//   u2c_dump [秒数=5] [bitrate=1000000] [send <ID十六进制> <数据十六进制>]... [listen]
// 打开 USB2CAN（经典 CAN），开始时发出 send 指定的帧，然后收帧：
// 每帧一行；Cyphal 传输按（端口、源节点）重组，完整后解码心跳、GetInfo 应答，其它主题打印十六进制。
#include "u2c2device.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMap>
#include <QTimer>

#include <cstdio>

static void out(const QString &s)
{
    std::printf("%s\n", s.toLocal8Bit().constData());
    std::fflush(stdout);
}

struct Transfer
{
    QByteArray data;
    bool active = false;
    int toggle = 0;
};

static quint16 crc16(const QByteArray &d)
{
    quint16 crc = 0xFFFF;
    for (char ch : d) {
        crc ^= quint16(quint8(ch)) << 8;
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

static quint32 u32(const QByteArray &d, int i)
{
    return quint32(quint8(d[i])) | quint32(quint8(d[i + 1])) << 8 | quint32(quint8(d[i + 2])) << 16
        | quint32(quint8(d[i + 3])) << 24;
}

static quint16 u16(const QByteArray &d, int i)
{
    return quint16(quint8(d[i]) | quint8(d[i + 1]) << 8);
}

static QString describeTransfer(bool service, bool request, int port, int src, int dst, const QByteArray &p)
{
    if (!service && port == 7509 && p.size() >= 7) {
        static const char *health[] = {"NOMINAL", "ADVISORY", "CAUTION", "WARNING"};
        static const char *mode[] = {"OPERATIONAL", "INITIALIZATION", "MAINTENANCE", "SOFTWARE_UPDATE"};
        return QStringLiteral("Heartbeat  uptime %1 s  %2  %3  vendor %4")
            .arg(u32(p, 0)).arg(QString::fromLatin1(health[quint8(p[4]) & 3]))
            .arg(QString::fromLatin1(mode[qMin(quint8(p[5]) & 7, 3)])).arg(quint8(p[6]));
    }
    if (!service && port == 1100 && p.size() >= 11) {
        const quint8 f = quint8(p[10]);
        QStringList fl;
        fl << (f & 1 ? "EEPROM" : f & 0x20 ? "EEPROM写保护" : "EEPROM✗") << (f & 2 ? "9555" : "9555✗");
        if (f & 4) fl << "ID跳线";
        if (f & 16) fl << "ID存EEPROM";
        if (f & 8) fl << "ID冲突";
        QString bus;
        if (p.size() >= 12)
            bus = QStringLiteral("  总线 CAN0%1 CAN1%2").arg(p[11] & 1 ? "✓" : "✗").arg(p[11] & 2 ? "✓" : "✗");
        return QStringLiteral("IO状态  ADC %1  DAC %2  LED %3  输入 %4  上电 #%5  [%6]%7")
            .arg(u16(p, 0)).arg(u16(p, 2)).arg(quint8(p[4]), 2, 16, QLatin1Char('0'))
            .arg(quint8(p[5]), 2, 16, QLatin1Char('0')).arg(u32(p, 6)).arg(fl.join(' ')).arg(bus);
    }
    if (service && port == 430 && !request && p.size() >= 34) {
        const int nameLen = quint8(p[30]);
        return QStringLiteral("GetInfo 应答 → %1  协议 %2.%3  硬件 %4.%5  软件 %6.%7  UID %8  名称 %9")
            .arg(dst).arg(quint8(p[0])).arg(quint8(p[1])).arg(quint8(p[2])).arg(quint8(p[3]))
            .arg(quint8(p[4])).arg(quint8(p[5])).arg(QString::fromLatin1(p.mid(14, 12).toHex()))
            .arg(QString::fromLatin1(p.mid(31, nameLen)));
    }
    return QStringLiteral("%1 %2 %3  [%4] %5")
        .arg(service ? (request ? QStringLiteral("请求") : QStringLiteral("应答")) : QStringLiteral("主题"))
        .arg(port).arg(service ? QStringLiteral("→ %1").arg(dst) : QString()).arg(p.size())
        .arg(QString::fromLatin1(p.toHex(' ')));
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    const int seconds = args.value(0, QStringLiteral("5")).toInt();
    const int bitrate = args.value(1, QStringLiteral("1000000")).toInt();

    U2c2Device dev;
    CanDevice::Config cfg;
    cfg.fd = false;
    cfg.bitrate = bitrate;
    cfg.nominalSp = 875;
    if (args.contains(QStringLiteral("listen")))
        cfg.mode = CanDevice::ListenOnly;   // 只听：不发 ACK、不发帧
    QObject::connect(&dev, &CanDevice::errorOccurred, [](const QString &m) { out(QStringLiteral("错误: %1").arg(m)); });
    if (!dev.open(cfg)) {
        out(QStringLiteral("打不开 USB2CAN"));
        return 1;
    }

    QObject::connect(&dev, &CanDevice::busStatusChanged, [](const CanBusStatus &st) {
        out(QStringLiteral("总线状态: %1  TEC %2  REC %3  接收溢出 %5  发送丢弃 %6  设备收 %7 发 %8  最近错误 %4").arg(st.stateText()).arg(st.tec)
                .arg(st.rec).arg(st.lastErrorText()).arg(st.rxOverruns).arg(st.txDropped).arg(st.rxFrames)
                .arg(st.txFrames) + (st.busErrors ? QStringLiteral("  错误帧 %1").arg(st.busErrors) : QString()));
    });
    for (const QString &line : dev.infoLines())
        out(QStringLiteral("设备: %1").arg(line));

    QMap<quint64, Transfer> transfers;
    QMap<QString, int> counts;
    int frames = 0;
    QElapsedTimer clock;
    clock.start();

    QObject::connect(&dev, &CanDevice::framesReceived, [&](const QVector<CanFrame> &list) {
        for (const CanFrame &f : list) {
            ++frames;
            const QString t = QString::number(clock.elapsed() / 1000.0, 'f', 3);
            if (f.busError) {
                out(QStringLiteral("%1 错误帧 %2").arg(t, CanUtil::busErrorText(f)));
                continue;
            }
            if (!f.extended || f.data.isEmpty()) {
                out(QStringLiteral("%1 %2 %3 [%4] %5").arg(t, f.tx ? "TX" : "RX", CanUtil::idToHex(f.id, f.extended))
                        .arg(f.data.size()).arg(QString::fromLatin1(f.data.toHex(' '))));
                continue;
            }
            const bool service = f.id & (1u << 25);
            const bool request = service && (f.id & (1u << 24));
            const int src = f.id & 0x7F;
            const int port = service ? int((f.id >> 14) & 0x1FF) : int((f.id >> 8) & 0x1FFF);
            const int dst = service ? int((f.id >> 7) & 0x7F) : -1;
            const quint8 tail = quint8(f.data.back());
            const bool sot = tail & 0x80, eot = tail & 0x40;
            const int toggle = (tail >> 5) & 1;
            const int tid = tail & 0x1F;
            out(QStringLiteral("%1 %2 %3 [%4] %5   src %6 %7 %8 tid %9%10%11")
                    .arg(t, f.tx ? "TX" : "RX", CanUtil::idToHex(f.id, true)).arg(f.data.size())
                    .arg(QString::fromLatin1(f.data.toHex(' ')), -26).arg(src)
                    .arg(service ? (request ? "req" : "rsp") : "msg").arg(port).arg(tid)
                    .arg(sot ? " SOT" : "").arg(eot ? " EOT" : ""));
            const quint64 key = (quint64(f.id & 0x1FFFFF80u) << 8) | quint64(src);
            Transfer &tr = transfers[key];
            if (sot) {
                tr.data.clear();
                tr.active = true;
                tr.toggle = toggle;
            } else if (!tr.active || toggle != tr.toggle) {
                tr.active = false;
                continue;
            }
            tr.data += f.data.left(f.data.size() - 1);
            tr.toggle ^= 1;
            if (!eot)
                continue;
            tr.active = false;
            QByteArray payload = tr.data;
            if (!sot) {   // 多帧：去掉并校验传输 CRC（尾部 2 字节，大端）
                if (payload.size() < 2 || crc16(payload) != 0) {
                    out(QStringLiteral("      ⚠ 多帧传输 CRC 错"));
                    continue;
                }
                payload.chop(2);
            }
            const QString what = describeTransfer(service, request, port, src, dst, payload);
            out(QStringLiteral("      ▶ 节点 %1  %2").arg(src).arg(what));
            counts[QStringLiteral("节点 %1 %2 %3").arg(src, 3).arg(service ? (request ? "请求" : "应答") : "主题")
                       .arg(port)]++;
        }
    });

    // 开始时发送指定的帧
    for (int i = 2; i + 2 < args.size(); i += 3) {
        if (args.value(i) != QLatin1String("send"))
            break;
        CanFrame f;
        f.id = args.value(i + 1).toUInt(nullptr, 16);
        f.extended = true;
        f.data = QByteArray::fromHex(args.value(i + 2).toLatin1());
        out(QStringLiteral("发送 %1 [%2] %3").arg(CanUtil::idToHex(f.id, true)).arg(f.data.size())
                .arg(QString::fromLatin1(f.data.toHex(' '))));
        dev.send(f);
    }

    QEventLoop loop;
    QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
    loop.exec();
    dev.close();

    out(QStringLiteral("\n== %1 秒，%2 帧，完整传输：").arg(seconds).arg(frames));
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        out(QStringLiteral("  %1  × %2").arg(it.key()).arg(it.value()));
    return 0;
}
