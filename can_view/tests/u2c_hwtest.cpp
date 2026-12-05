// U2C 硬件联调：STM32(U2C) 与另一个 SLCAN 适配器接在同一条 CAN 总线上，互相收发并核对。
// 用法: u2c_hwtest <U2C串口 | usb> <SLCAN串口>
//   u2c_hwtest COM5 COM6    U2C v1（CDC 虚拟串口）
//   u2c_hwtest usb COM6     U2C v2（WinUSB 批量端点）
#include "slcandevice.h"
#include "u2cdevice.h"
#ifdef HAVE_WINUSB
#include "u2c2device.h"
#endif

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

#include <cstdio>
#include <functional>

static int g_fail = 0;

static void check(bool ok, const QString &what)
{
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    if (!ok)
        ++g_fail;
}

static void waitUntil(const std::function<bool()> &cond, int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < timeoutMs) {
        QEventLoop loop;
        QTimer::singleShot(5, &loop, &QEventLoop::quit);
        loop.exec();
    }
}

static QString describe(const CanFrame &f)
{
    return QStringLiteral("%1 %2%3%4 [%5] %6")
        .arg(CanUtil::idToHex(f.id, f.extended))
        .arg(f.fd ? QStringLiteral("FD") : QStringLiteral("CAN"))
        .arg(f.brs ? QStringLiteral("+BRS") : QString())
        .arg(f.remote ? QStringLiteral(" RTR") : QString())
        .arg(f.data.size())
        .arg(f.remote ? QString() : CanUtil::dataToHex(f.data.left(16)));
}

static bool sameFrame(const CanFrame &a, const CanFrame &b)
{
    return a.id == b.id && a.extended == b.extended && a.fd == b.fd && a.brs == b.brs && a.remote == b.remote
           && a.data.size() == b.data.size() && (a.remote || a.data == b.data);
}

static CanFrame frame(quint32 id, bool ext, const QByteArray &data, bool fd = false, bool brs = false, bool rtr = false)
{
    CanFrame f;
    f.id = id;
    f.extended = ext;
    f.data = data;
    f.fd = fd;
    f.brs = brs;
    f.remote = rtr;
    return f;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString u2cPort = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("COM5");
    const QString slcanPort = argc > 2 ? QString::fromLocal8Bit(argv[2]) : QStringLiteral("COM6");

    CanDevice::Config cfg;
    cfg.fd = true;
    cfg.bitrate = 500000;
    cfg.dataBitrate = 2000000;

    const bool v2 = u2cPort.compare(QLatin1String("usb"), Qt::CaseInsensitive) == 0;
    CanDevice *dut = nullptr;
    std::function<int()> pendingTx;
#ifdef HAVE_WINUSB
    if (v2) {
        auto *d = new U2c2Device(&app);
        pendingTx = [d] { return d->pendingTx(); };
        dut = d;
    }
#endif
    if (!dut) {
        auto *d = new U2cDevice(&app);
        pendingTx = [d] { return d->pendingTx(); };
        dut = d;
    }
    CanDevice &u2c = *dut;
    SlcanDevice peer;
    QVector<CanFrame> u2cRx, u2cTx, peerRx;
    QStringList u2cErrors;
    CanBusStatus lastStatus;
    int statusCount = 0;

    QObject::connect(&u2c, &CanDevice::framesReceived, [&](const QVector<CanFrame> &fs) {
        for (const CanFrame &f : fs)
            (f.tx ? u2cTx : u2cRx).append(f);
    });
    QObject::connect(&u2c, &CanDevice::errorOccurred, [&](const QString &e) { u2cErrors << e; });
    QObject::connect(&u2c, &CanDevice::busStatusChanged, [&](const CanBusStatus &s) { lastStatus = s; ++statusCount; });
    QObject::connect(&peer, &CanDevice::framesReceived, [&](const QVector<CanFrame> &fs) { peerRx += fs; });

    std::printf("== 打开设备\n");
    cfg.port = v2 ? QString() : u2cPort;
    const bool u2cOpen = u2c.open(cfg);
    check(u2cOpen, QStringLiteral("%1 打开 %2").arg(v2 ? QStringLiteral("U2C v2 (WinUSB)") : QStringLiteral("U2C ") + u2cPort,
                                                   u2cErrors.join(QLatin1Char(';'))));
    if (!u2cOpen)
        return 1;
    for (const QString &l : u2c.infoLines())
        std::printf("      %s\n", qPrintable(l));

    cfg.port = slcanPort;
    check(peer.open(cfg), QStringLiteral("SLCAN %1 打开").arg(slcanPort));
    waitUntil([] { return false; }, 300);

    std::printf("== U2C 发送 -> SLCAN 接收\n");
    const QVector<CanFrame> sent = {
        frame(0x111, false, QByteArray::fromHex("0102030405060708")),
        frame(0x18FF0001, true, QByteArray::fromHex("AABBCC")),
        frame(0x222, false, QByteArray(64, '\x5A'), true, true),
        frame(0x333, false, QByteArray(4, '\0'), false, false, true),
        frame(0x444, false, QByteArray::fromHex("000102030405060708090A0B"), true, false),
    };
    u2cTx.clear();
    peerRx.clear();
    for (const CanFrame &f : sent)
        u2c.send(f);
    waitUntil([&] { return u2cTx.size() >= sent.size() && peerRx.size() >= sent.size(); }, 1000);
    check(u2cTx.size() == sent.size(), QStringLiteral("收到 %1/%2 个发送确认").arg(u2cTx.size()).arg(sent.size()));
    bool allOk = true;
    for (const CanFrame &f : u2cTx)
        allOk = allOk && !f.error;
    check(allOk, QStringLiteral("发送确认全部成功"));
    for (int i = 0; i < sent.size(); ++i) {
        const bool ok = i < peerRx.size() && sameFrame(sent[i], peerRx[i]);
        check(ok, QStringLiteral("对端收到 %1").arg(describe(i < peerRx.size() ? peerRx[i] : sent[i])));
    }

    std::printf("== SLCAN 发送 -> U2C 接收\n");
    const QVector<CanFrame> back = {
        frame(0x7FF, false, QByteArray::fromHex("DEADBEEF")),
        frame(0x1ABCDEF0, true, QByteArray::fromHex("0011223344556677")),
        frame(0x055, false, QByteArray(32, '\x33'), true, true),
    };
    u2cRx.clear();
    for (const CanFrame &f : back)
        peer.send(f);
    waitUntil([&] { return u2cRx.size() >= back.size(); }, 1000);
    for (int i = 0; i < back.size(); ++i) {
        const bool ok = i < u2cRx.size() && sameFrame(back[i], u2cRx[i]);
        check(ok, QStringLiteral("U2C 收到 %1").arg(describe(i < u2cRx.size() ? u2cRx[i] : back[i])));
    }
    if (u2cRx.size() >= 2)
        std::printf("      设备时间戳: %llu us, 相邻两帧间隔 %lld us\n", (unsigned long long)u2cRx[0].timestampUs,
                    (long long)(u2cRx[1].timestampUs - u2cRx[0].timestampUs));

    std::printf("== 连发 500 帧（流控）\n");
    u2cTx.clear();
    peerRx.clear();
    u2cErrors.clear();
    QElapsedTimer burst;
    burst.start();
    for (int i = 0; i < 500; ++i) {
        QByteArray d(8, '\0');
        d[0] = char(i & 0xFF);
        d[1] = char(i >> 8);
        u2c.send(frame(0x200 + (i % 16), false, d));
    }
    waitUntil([&] { return u2cTx.size() >= 500 && peerRx.size() >= 500; }, 5000);
    const qint64 ms = burst.elapsed();
    check(u2cTx.size() == 500, QStringLiteral("发送确认 %1/500，用时 %2 ms（约 %3 帧/秒）")
                                   .arg(u2cTx.size()).arg(ms).arg(ms > 0 ? u2cTx.size() * 1000 / ms : 0));
    bool ordered = peerRx.size() == 500;
    for (int i = 0; ordered && i < 500; ++i)
        ordered = quint8(peerRx[i].data[0]) == (i & 0xFF) && quint8(peerRx[i].data[1]) == (i >> 8);
    check(ordered, QStringLiteral("对端收到 %1/500，顺序与内容正确").arg(peerRx.size()));
    check(u2cErrors.isEmpty(), QStringLiteral("无发送错误 %1").arg(u2cErrors.join(QLatin1Char(';'))));

    std::printf("== 每 10 ms 发一帧，测发送确认延迟\n");
    {
        QVector<qint64> sentAt;
        QVector<qint64> latency;
        QElapsedTimer clock;
        clock.start();
        auto conn = QObject::connect(&u2c, &CanDevice::framesReceived, &app, [&](const QVector<CanFrame> &fs) {
            for (const CanFrame &f : fs)
                if (f.tx && latency.size() < sentAt.size())
                    latency.append(clock.elapsed() - sentAt[latency.size()]);
        });
        for (int i = 0; i < 20; ++i) {
            sentAt.append(clock.elapsed());
            u2c.send(frame(0x321, false, QByteArray(8, char(i))));
            waitUntil([] { return false; }, 10);
        }
        waitUntil([&] { return latency.size() >= 20; }, 2000);
        QObject::disconnect(conn);
        qint64 worst = 0;
        QStringList all;
        for (qint64 l : latency) {
            worst = qMax(worst, l);
            all << QString::number(l);
        }
        std::printf("      确认延迟(ms): %s\n", qPrintable(all.join(QLatin1Char(' '))));
        check(latency.size() == 20 && worst < 50, QStringLiteral("20 帧全部确认，最大延迟 %1 ms").arg(worst));
    }

    std::printf("== 总线状态\n");
    waitUntil([&] { return statusCount > 0; }, 1500);
    check(statusCount > 0 && lastStatus.state == CanBusStatus::ErrorActive,
          QStringLiteral("状态上报 %1 TEC %2 REC %3").arg(lastStatus.stateText()).arg(lastStatus.tec).arg(lastStatus.rec));

    std::printf("== 无节点应答（关闭 SLCAN 对端）\n");
    peer.close();
    u2cTx.clear();
    u2c.send(frame(0x5A5, false, QByteArray::fromHex("01")));
    statusCount = 0;
    waitUntil([&] { return statusCount > 0 && lastStatus.state != CanBusStatus::ErrorActive; }, 2500);
    check(u2cTx.isEmpty(), QStringLiteral("没有应答时不报告发送成功（待发送 %1 帧）").arg(pendingTx()));
    check(lastStatus.state == CanBusStatus::ErrorPassive || lastStatus.state == CanBusStatus::ErrorWarning,
          QStringLiteral("状态变为 %1 TEC %2 最近错误 %3").arg(lastStatus.stateText()).arg(lastStatus.tec).arg(lastStatus.lastErrorText()));

    std::printf("== 吞吐：内部回环 1M/4M CANFD 64 字节 BRS\n");
    {
        u2c.close();
        CanDevice::Config lb = cfg;
        lb.port = v2 ? QString() : u2cPort;
        lb.mode = CanDevice::Loopback;
        lb.bitrate = 1000000;
        lb.dataBitrate = 4000000;
        lb.dataSp = 750;
        check(u2c.open(lb), QStringLiteral("回环模式打开"));
        waitUntil([] { return false; }, 200);

        for (const bool fd : {true, false}) {
            const int n = fd ? 3000 : 5000;
            u2cTx.clear();
            u2cRx.clear();
            u2cErrors.clear();
            QElapsedTimer t;
            t.start();
            for (int i = 0; i < n; ++i) {
                QByteArray d(fd ? 64 : 8, char(i));
                d[0] = char(i & 0xFF);
                d[1] = char(i >> 8);
                u2c.send(frame(0x100 + (i & 0x3F), false, d, fd, fd));
            }
            waitUntil([&] { return u2cTx.size() >= n && u2cRx.size() >= n; }, 20000);
            const double sec = t.elapsed() / 1000.0;
            const int bytes = fd ? 64 : 8;
            bool order = u2cRx.size() == n;
            for (int i = 0; order && i < n; ++i)
                order = quint8(u2cRx[i].data[0]) == (i & 0xFF) && quint8(u2cRx[i].data[1]) == quint8(i >> 8);
            std::printf("      %s: %d 帧 %.2f s, 发送确认 %d, 回环接收 %d, %.0f 帧/秒, CAN 载荷 %.1f KB/s (收发合计)\n",
                        fd ? "CANFD 64B" : "CAN 8B", n, sec, int(u2cTx.size()), int(u2cRx.size()),
                        u2cRx.size() / sec, u2cRx.size() * bytes * 2 / sec / 1024.0);
            check(u2cTx.size() == n && order && u2cErrors.isEmpty(),
                  QStringLiteral("%1 全部确认、回环接收顺序正确 %2").arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN"))
                      .arg(u2cErrors.join(QLatin1Char(';'))));
        }
    }

    u2c.close();
    std::printf("\n%s: %d 项失败\n", g_fail == 0 ? "全部通过" : "有失败", g_fail);
    return g_fail == 0 ? 0 : 1;
}
