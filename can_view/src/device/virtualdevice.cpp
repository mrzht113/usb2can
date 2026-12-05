#include "virtualdevice.h"

#include <QRandomGenerator>
#include <QtMath>

#include <utility>

VirtualDevice::VirtualDevice(QObject *parent)
    : CanDevice(parent)
{
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, &VirtualDevice::onTick);
}

bool VirtualDevice::open(const Config &cfg)
{
    m_cfg = cfg;
    m_sims = {
        {0x0C0, false, false, 8, 1},       // 10ms  发动机
        {0x1A0, false, false, 8, 2},       // 20ms  车速
        {0x2F1, false, false, 4, 10},      // 100ms 档位
        {0x3E8, false, false, 8, 50},      // 500ms 心跳
        {0x18FEF100, true, false, 8, 10},  // 100ms J1939 CCVS
        {0x181, false, false, 8, 10},      // 100ms CANopen 节点1 TPDO1
        {0x701, false, false, 1, 100},     // 1s    CANopen 节点1 心跳
        {0x601, false, false, 8, 200},     // 2s    CANopen SDO 读 0x1000:00
        {0x581, false, false, 8, 200},     //       CANopen SDO 读响应
        {0x107D552A, true, false, 8, 100}, // 1s    Cyphal Heartbeat，节点 42
        {0x1401550A, true, false, 8, 100}, // 1s    DroneCAN NodeStatus，节点 10
    };
    if (cfg.fd)
        m_sims.append({0x456, false, true, 64, 20}); // 200ms CANFD

    m_tick = 0;
    m_echo.clear();
    m_open = true;
    startClock();
    if (cfg.mode != Loopback)
        m_timer.start();
    return true;
}

void VirtualDevice::close()
{
    m_timer.stop();
    m_open = false;
}

bool VirtualDevice::send(const CanFrame &frame)
{
    if (!m_open)
        return false;
    if (m_cfg.mode == ListenOnly) {
        emit errorOccurred(QStringLiteral("只听模式下不能发送"));
        return false;
    }
    if (frame.fd && !m_cfg.fd) {
        emit errorOccurred(QStringLiteral("设备未工作在 CANFD 模式"));
        return false;
    }
    if (m_cfg.mode == Loopback) {
        CanFrame echo = frame;
        echo.tx = false;
        echo.timestampUs = nowUs();
        echo.sysTime = QDateTime::currentDateTime();
        if (m_echo.isEmpty())
            QTimer::singleShot(0, this, &VirtualDevice::flushEcho);
        m_echo.append(echo);
    }
    return true;
}

void VirtualDevice::flushEcho()
{
    if (m_echo.isEmpty())
        return;
    QVector<CanFrame> frames;
    frames.swap(m_echo);
    emit framesReceived(frames);
}

void VirtualDevice::onTick()
{
    ++m_tick;
    const quint64 ts = nowUs();
    const QDateTime now = QDateTime::currentDateTime();
    auto *rng = QRandomGenerator::global();

    QVector<CanFrame> frames;
    for (const SimMessage &sim : std::as_const(m_sims)) {
        if (m_tick % sim.periodTicks != 0)
            continue;

        CanFrame f;
        f.id = sim.id;
        f.extended = sim.extended;
        f.fd = sim.fd;
        f.brs = sim.fd;
        f.timestampUs = ts;
        f.sysTime = now;
        f.data.resize(sim.len);

        const quint64 cnt = m_tick / sim.periodTicks;
        switch (sim.id) {
        case 0x0C0: {
            const int rpm = 800 + int(2500 * (1 + qSin(m_tick / 300.0)));
            f.data[0] = char(rpm & 0xFF);
            f.data[1] = char(rpm >> 8);
            f.data[2] = char(80 + rng->bounded(5)); // 水温
            for (int i = 3; i < 7; ++i)
                f.data[i] = char(rng->bounded(256));
            f.data[7] = char(cnt & 0x0F);
            break;
        }
        case 0x1A0: {
            const int speed = int(60 + 40 * qSin(m_tick / 500.0)) * 100;
            f.data[0] = char(speed & 0xFF);
            f.data[1] = char(speed >> 8);
            for (int i = 2; i < 8; ++i)
                f.data[i] = 0;
            f.data[7] = char(cnt & 0xFF);
            break;
        }
        case 0x601: // 读设备类型 0x1000:00
            f.data = QByteArray::fromHex("4000100000000000");
            break;
        case 0x581: // 响应 0x00020192
            f.data = QByteArray::fromHex("4300100092010200");
            break;
        case 0x701:
            f.data[0] = char(0x05); // 运行
            break;
        case 0x107D552A:   // Cyphal Heartbeat: uptime, health, mode, vssc, 尾字节(单帧 T=1)
        case 0x1401550A: { // DroneCAN NodeStatus: uptime, health/mode, vendor, 尾字节(单帧 T=0)
            const quint32 uptime = quint32(ts / 1000000);
            for (int i = 0; i < 4; ++i)
                f.data[i] = char((uptime >> (8 * i)) & 0xFF);
            f.data[4] = 0;
            f.data[5] = 0;
            f.data[6] = sim.id == 0x107D552A ? char(0) : char(0x12);
            f.data[7] = char((sim.id == 0x107D552A ? 0xE0 : 0xC0) | (cnt & 0x1F));
            break;
        }
        default:
            for (int i = 0; i < sim.len; ++i)
                f.data[i] = char((cnt + i) & 0xFF);
            break;
        }
        frames.append(f);
    }

    // 偶尔出现一个随机 ID 的帧
    if (rng->bounded(100) == 0) {
        CanFrame f;
        f.id = rng->bounded(0x7FF);
        f.timestampUs = ts;
        f.sysTime = now;
        f.data.resize(rng->bounded(9));
        for (int i = 0; i < f.data.size(); ++i)
            f.data[i] = char(rng->bounded(256));
        frames.append(f);
    }

    if (!frames.isEmpty())
        emit framesReceived(frames);
}
