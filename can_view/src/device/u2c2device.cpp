#include "u2c2device.h"

#include "u2c2_proto.h"
#include "u2c2command.h"
#include "winusblink.h"

#include <QElapsedTimer>
#include <QThread>

#include <cstring>

static_assert(sizeof(u2c2_rec_t) == 4, "u2c2_rec_t layout");
static_assert(sizeof(u2c2_frame_rec_t) == 16, "u2c2_frame_rec_t layout");
static_assert(sizeof(u2c2_tx_event_rec_t) == 16, "u2c2_tx_event_rec_t layout");
static_assert(sizeof(u2c2_status_rec_t) == 32, "u2c2_status_rec_t layout");
static_assert(sizeof(u2c2_time_sync_rec_t) == 16, "u2c2_time_sync_rec_t layout");
static_assert(sizeof(u2c2_info_t) == 80, "u2c2_info_t layout");

template<typename T>
static QByteArray toBytes(const T &value)
{
    return QByteArray(reinterpret_cast<const char *>(&value), int(sizeof(T)));
}

// 新版本设备的结构可能更长（多出部分忽略），老版本可能更短（缺的字段为 0）
template<typename T>
static T fromBytes(const QByteArray &data, int offset = 0)
{
    T value;
    std::memset(&value, 0, sizeof(T));
    const int n = qMin(int(sizeof(T)), int(data.size()) - offset);
    if (n > 0)
        std::memcpy(&value, data.constData() + offset, size_t(n));
    return value;
}

static QString txStatusText(int st)
{
    switch (st) {
    case U2C_TX_QUEUE_FULL: return QStringLiteral("设备发送队列满");
    case U2C_TX_NOT_OPEN: return QStringLiteral("通道未打开");
    case U2C_TX_INVALID: return QStringLiteral("帧格式无效");
    case U2C_TX_ABORTED: return QStringLiteral("发送被中止（通道关闭或总线关闭）");
    case U2C_TX_LISTEN_ONLY: return QStringLiteral("只听模式不能发送");
    default: return QStringLiteral("未知原因 %1").arg(st);
    }
}

static QString rateText(quint32 rate)
{
    if (rate >= 1000000 && rate % 1000000 == 0)
        return QStringLiteral("%1M").arg(rate / 1000000);
    if (rate % 1000 == 0)
        return QStringLiteral("%1k").arg(rate / 1000);
    return QString::number(rate);
}

QList<QPair<QString, QString>> U2c2Device::availableDevices()
{
    QList<QPair<QString, QString>> list;
    for (const WinUsbLink::DeviceEntry &e : WinUsbLink::enumerate(QStringLiteral(U2C2_INTERFACE_GUID)))
        list.append({e.path, QStringLiteral("U2C v2 USB 设备  [SN %1]").arg(e.serial)});
    return list;
}

U2c2Device::U2c2Device(QObject *parent)
    : CanDevice(parent)
{
}

U2c2Device::~U2c2Device()
{
    close();
}

QString U2c2Device::name() const
{
    return m_info.name.isEmpty() ? QStringLiteral("USB2CAN(U2C v2)") : QStringLiteral("%1 (U2C v2)").arg(m_info.name);
}

QStringList U2c2Device::infoLines() const
{
    if (m_info.protoVersion == 0)
        return {};
    QStringList lines;
    lines << QStringLiteral("固件: v%1.%2  硬件: v%3").arg(m_info.fwVersion >> 8).arg(m_info.fwVersion & 0xFF).arg(m_info.hwVersion);
    lines << QStringLiteral("序列号: %1").arg(m_info.serial);
    lines << QStringLiteral("协议: U2C v%1.%2 (WinUSB 批量)").arg(m_info.protoVersion >> 8).arg(m_info.protoVersion & 0xFF);
    lines << QStringLiteral("CAN时钟: %1 MHz  发送信用: %2").arg(m_info.canClock / 1e6, 0, 'g', 4).arg(m_info.txCredits);
    lines << QStringLiteral("批量传输: IN %1 B / OUT %2 B").arg(m_info.maxInTransfer).arg(m_info.maxOutTransfer);
    if (!(m_info.features & U2C_FEAT_BUS_ERRORS))
        lines << QStringLiteral("错误帧: 固件不上报（需要 v2.6 以上）");
    if (!m_timingText.isEmpty())
        lines << m_timingText.split(QLatin1Char('\n'));
    return lines;
}

bool U2c2Device::command(quint8 request, const QByteArray &payload, QString *error, int timeoutMs)
{
    return u2c2Command(*m_link, request, payload, error, timeoutMs);
}

void U2c2Device::fail(const QString &message)
{
    emit errorOccurred(message);
    if (m_link) {
        m_link->close();
        m_link->deleteLater();
        m_link = nullptr;
    }
}

bool U2c2Device::open(const Config &cfg)
{
    close();
    m_cfg = cfg;
    m_info = Info();
    m_timingText.clear();
    m_lastTs = 0;
    m_tsHigh = 0;
    m_busErrors = 0;

    QString path = cfg.port;
    if (path.isEmpty()) {
        const auto devices = availableDevices();
        if (devices.isEmpty()) {
            emit errorOccurred(QStringLiteral("没有找到 U2C v2 USB 设备"));
            return false;
        }
        path = devices.first().first;
    }

    m_link = new WinUsbLink(this);
    connect(m_link, &WinUsbLink::transferReceived, this, &U2c2Device::onTransfer);
    connect(m_link, &WinUsbLink::readError, this, &CanDevice::errorOccurred);
    // 批量读失败后读线程已退出，设备不再收数据：多数是 USB 被拔出，按设备丢失处理
    connect(m_link, &WinUsbLink::readError, this, &CanDevice::deviceLost);

    QString error;
    if (!m_link->open(path, U2C2_EP_IN, U2C2_EP_OUT, &error)) {
        fail(error);
        return false;
    }

    // 1. 设备信息与版本检查
    QByteArray r;
    if (!m_link->controlIn(U2C2_REQ_GET_INFO, 0, &r, int(sizeof(u2c2_info_t)), &error)) {
        fail(QStringLiteral("读取设备信息失败：%1").arg(error));
        return false;
    }
    const u2c2_info_t info = fromBytes<u2c2_info_t>(r);
    m_info.protoVersion = info.proto_version;
    m_info.fwVersion = info.fw_version;
    m_info.hwVersion = info.hw_version;
    m_info.channels = info.channel_count;
    m_info.features = info.features;
    m_info.canClock = info.can_clock_hz;
    m_info.txCredits = qMax(1, int(info.tx_credits));
    m_info.maxInTransfer = qBound(64, int(info.max_in_transfer), 1 << 20);
    m_info.maxOutTransfer = qBound(64, int(info.max_out_transfer), 1 << 20);
    m_info.serial = QString::fromLatin1(info.serial, int(qstrnlen(info.serial, sizeof(info.serial))));
    m_info.name = QString::fromLatin1(info.name, int(qstrnlen(info.name, sizeof(info.name))));

    if ((m_info.protoVersion >> 8) != U2C2_PROTO_VERSION_MAJOR) {
        fail(QStringLiteral("设备协议版本 v%1.%2 与上位机 v%3.%4 不兼容")
                 .arg(m_info.protoVersion >> 8).arg(m_info.protoVersion & 0xFF)
                 .arg(U2C2_PROTO_VERSION_MAJOR).arg(U2C2_PROTO_VERSION_MINOR));
        return false;
    }
    if (cfg.fd && !(m_info.features & U2C_FEAT_CANFD)) {
        fail(QStringLiteral("设备不支持 CANFD"));
        return false;
    }

    // 读线程先跑起来：通道打开前到达的旧数据会被丢弃
    m_link->startReading(m_info.maxInTransfer, 4);

    // 上次异常退出时通道可能还开着
    command(U2C2_REQ_CLOSE, QByteArray(), &error);

    // 2. 批量流参数
    u2c2_stream_t stream{};
    stream.in_transfer_size = 0; // 设备最大值
    stream.in_latency_us = quint16(qBound(0, m_inLatencyUs, 60000));
    stream.status_period_ms = 1000;
    if (!command(U2C2_REQ_SET_STREAM, toBytes(stream), &error)) {
        fail(QStringLiteral("设置传输参数失败：%1").arg(error));
        return false;
    }

    // 3. 位时序：只给波特率和采样点，由设备按自己的时钟计算
    u2c_bittiming_req_t bt{};
    bt.nominal_bitrate = quint32(cfg.bitrate);
    bt.nominal_sp = quint16(cfg.nominalSp);
    bt.data_bitrate = cfg.fd ? quint32(cfg.dataBitrate) : 0;
    bt.data_sp = quint16(cfg.dataSp);
    if (!command(U2C2_REQ_SET_BITTIMING, toBytes(bt), &error)) {
        fail(QStringLiteral("设置波特率失败：%1（设备时钟 %2 MHz 可能无法精确产生该波特率）")
                 .arg(error).arg(m_info.canClock / 1e6, 0, 'g', 4));
        return false;
    }
    if (m_link->controlIn(U2C2_REQ_GET_BITTIMING, 0, &r, int(sizeof(u2c_bittiming_result_t)), &error)) {
        const u2c_bittiming_result_t res = fromBytes<u2c_bittiming_result_t>(r);
        m_timingText = QStringLiteral("仲裁域: %1bps 采样点 %2%  (分频 %3, %4+%5 tq)")
                           .arg(rateText(res.nominal_bitrate)).arg(res.nominal_sp / 10.0, 0, 'f', 1)
                           .arg(res.nominal.prescaler).arg(1 + res.nominal.seg1).arg(res.nominal.seg2);
        if (cfg.fd)
            m_timingText += QStringLiteral("\n数据域: %1bps 采样点 %2%  (分频 %3, %4+%5 tq)")
                                .arg(rateText(res.data_bitrate)).arg(res.data_sp / 10.0, 0, 'f', 1)
                                .arg(res.data.prescaler).arg(1 + res.data.seg1).arg(res.data.seg2);
    }

    // 4. 打开通道
    u2c_open_req_t req{};
    switch (cfg.mode) {
    case ListenOnly: req.mode = U2C_MODE_LISTEN_ONLY; break;
    case Loopback: req.mode = U2C_MODE_LOOPBACK_INT; break;
    default: req.mode = U2C_MODE_NORMAL; break;
    }
    req.flags = U2C_OPEN_TX_EVENTS | (cfg.fd ? U2C_OPEN_FD : 0);
    if (!command(U2C2_REQ_OPEN, toBytes(req), &error)) {
        fail(QStringLiteral("打开通道失败：%1").arg(error));
        return false;
    }

    m_credits = m_info.txCredits;
    startClock();
    m_open = true;
    return true;
}

void U2c2Device::close()
{
    if (m_link) {
        if (m_open) {
            QString error;
            command(U2C2_REQ_CLOSE, QByteArray(), &error);
        }
        m_link->close();
        m_link->deleteLater();
        m_link = nullptr;
    }
    m_open = false;
    m_txQueue.clear();
    m_inflight.clear();
}

bool U2c2Device::send(const CanFrame &frame)
{
    if (!m_open)
        return false;
    if (m_cfg.mode == ListenOnly) {
        emit errorOccurred(QStringLiteral("只听模式下不能发送"));
        return false;
    }
    if (m_txQueue.size() >= 100000) {
        emit errorOccurred(QStringLiteral("发送队列已满（%1 帧未发出），请检查总线是否有其它节点应答").arg(pendingTx()));
        return false;
    }
    m_txQueue.enqueue(frame);
    pumpTx();
    return true;
}

void U2c2Device::pumpTx()
{
    if (!m_open || m_txQueue.isEmpty())
        return;

    QByteArray batch;
    batch.reserve(m_info.maxOutTransfer);
    QString error;
    auto flush = [&] {
        if (batch.isEmpty())
            return;
        if (m_link->writeBulk(batch, &error))
            emit rawTraffic(true, batch);   // 一次批量 OUT 传输
        else
            emit errorOccurred(QStringLiteral("USB 写失败：%1").arg(error));
        batch.clear();
    };

    // 信用流控：在途帧数不超过设备发送队列深度，设备永远不会因队列满而丢帧
    while (!m_txQueue.isEmpty() && m_inflight.size() < m_credits) {
        const CanFrame &f = m_txQueue.head();
        const quint8 dlc = quint8(f.fd ? CanUtil::lenToDlc(f.data.size()) : qMin(int(f.data.size()), 8));
        const quint8 flags = quint8((f.extended ? U2C_FRAME_EXT : 0) | (f.remote ? U2C_FRAME_RTR : 0)
                                    | (f.fd ? U2C_FRAME_FD : 0) | (f.brs ? U2C_FRAME_BRS : 0));
        const int size = int(u2c2_frame_rec_size(flags, dlc));
        if (batch.size() + size > m_info.maxOutTransfer)
            flush();

        while (m_inflight.contains(m_nextHandle) || m_nextHandle == 0)
            ++m_nextHandle;
        const quint16 handle = m_nextHandle++;

        u2c2_frame_rec_t rec{};
        rec.hdr.type = U2C2_REC_FRAME;
        rec.hdr.channel = quint8(f.channel);
        rec.hdr.length = quint16(size);
        rec.id = f.id;
        rec.flags = flags;
        rec.dlc = dlc;
        rec.handle = handle;
        QByteArray bytes = toBytes(rec);
        if (!f.remote)
            bytes.append(f.data.left(int(u2c_dlc_to_len(dlc))));
        bytes.append(QByteArray(size - bytes.size(), '\0')); // 4 字节对齐
        batch.append(bytes);

        m_inflight.insert(handle, m_txQueue.dequeue());
    }
    flush();
}

quint64 U2c2Device::extendTimestamp(quint32 us)
{
    if (us < m_lastTs && (m_lastTs - us) > 0x80000000u)
        m_tsHigh += quint64(1) << 32;
    m_lastTs = us;
    return m_tsHigh | us;
}

void U2c2Device::handleFrame(const QByteArray &data, int pos, int length, QVector<CanFrame> &rx)
{
    const u2c2_frame_rec_t rec = fromBytes<u2c2_frame_rec_t>(data, pos);
    const int dlen = (rec.flags & U2C_FRAME_RTR) ? 0 : int(u2c_dlc_to_len(rec.dlc));
    if (int(sizeof(rec)) + dlen > length)
        return;

    CanFrame f;
    f.id = rec.id;
    f.extended = rec.flags & U2C_FRAME_EXT;
    f.remote = rec.flags & U2C_FRAME_RTR;
    f.fd = rec.flags & U2C_FRAME_FD;
    f.brs = rec.flags & U2C_FRAME_BRS;
    f.tx = rec.flags & U2C_FRAME_SELF;   // 板上协议节点（CANopen / Cyphal）自己发出的帧
    f.channel = data[pos + 1];
    f.timestampUs = extendTimestamp(rec.timestamp_us);
    f.sysTime = QDateTime::currentDateTime();
    f.data = f.remote ? QByteArray(qMin(int(rec.dlc), 8), '\0') : data.mid(pos + int(sizeof(rec)), dlen);
    rx.append(f);
}

void U2c2Device::onTransfer(const QByteArray &data)
{
    emit rawTraffic(false, data);
    if (!m_open)
        return; // 通道打开前的旧数据

    QVector<CanFrame> rx;
    QVector<CanFrame> txDone;
    int failed = 0;
    QString reason;
    const QDateTime now = QDateTime::currentDateTime();

    int pos = 0;
    while (pos + int(sizeof(u2c2_rec_t)) <= data.size()) {
        const u2c2_rec_t hdr = fromBytes<u2c2_rec_t>(data, pos);
        if (hdr.length < sizeof(u2c2_rec_t) || pos + hdr.length > data.size())
            break;

        switch (hdr.type) {
        case U2C2_REC_FRAME:
            handleFrame(data, pos, hdr.length, rx);
            break;
        case U2C2_REC_TX_EVENT: {
            const u2c2_tx_event_rec_t ev = fromBytes<u2c2_tx_event_rec_t>(data, pos);
            auto it = m_inflight.find(ev.handle);
            if (it == m_inflight.end())
                break;
            CanFrame f = it.value();
            m_inflight.erase(it);
            f.tx = true;
            f.timestampUs = extendTimestamp(ev.timestamp_us);
            f.sysTime = now;
            if (ev.status != U2C_TX_SENT) {
                f.error = true;
                ++failed;
                reason = txStatusText(ev.status);
            }
            txDone.append(f);
            break;
        }
        case U2C2_REC_STATUS: {
            const u2c_status_t st = fromBytes<u2c2_status_rec_t>(data, pos).status;
            CanBusStatus s;
            switch (st.state) {
            case U2C_BUS_ERROR_ACTIVE: s.state = CanBusStatus::ErrorActive; break;
            case U2C_BUS_ERROR_WARNING: s.state = CanBusStatus::ErrorWarning; break;
            case U2C_BUS_ERROR_PASSIVE: s.state = CanBusStatus::ErrorPassive; break;
            case U2C_BUS_OFF: s.state = CanBusStatus::BusOff; break;
            default: s.state = CanBusStatus::Stopped; break;
            }
            s.tec = st.tec;
            s.rec = st.rec;
            s.lastError = st.last_error;
            s.rxOverruns = st.rx_overruns;
            s.txDropped = st.tx_dropped;
            s.rxFrames = st.rx_frames;
            s.txFrames = st.tx_frames;
            s.busErrors = m_busErrors;
            emit busStatusChanged(s);
            break;
        }
        case U2C2_REC_BUS_ERROR: {
            if (hdr.length < sizeof(u2c2_bus_error_rec_t))
                break;
            const u2c2_bus_error_rec_t e = fromBytes<u2c2_bus_error_rec_t>(data, pos);
            CanFrame f;
            f.error = true;
            f.busError = true;
            f.errorCode = e.code;
            f.errorFlags = e.flags;
            f.errorState = e.state;
            f.tec = e.tec;
            f.rec = e.rec;
            f.errorCount = e.count;
            // 只在发送时出的错按发送方向显示
            f.tx = (e.flags & U2C2_BUSERR_TX) && !(e.flags & U2C2_BUSERR_RX);
            f.channel = hdr.channel;
            f.timestampUs = extendTimestamp(e.timestamp_us);
            f.sysTime = now;
            rx.append(f);
            m_busErrors = e.total;
            break;
        }
        case U2C2_REC_TIME_SYNC: {
            // 64 位设备时间：直接校准高 32 位，不依赖回绕推断
            const quint64 t = fromBytes<u2c2_time_sync_rec_t>(data, pos).time_us;
            m_tsHigh = t & ~quint64(0xFFFFFFFFu);
            m_lastTs = quint32(t);
            break;
        }
        default:
            break; // 新版本设备的扩展记录，忽略
        }
        pos += hdr.length;
    }

    if (!rx.isEmpty())
        emit framesReceived(rx);
    if (!txDone.isEmpty())
        emit framesReceived(txDone);
    if (failed > 0)
        emit errorOccurred(QStringLiteral("%1 帧发送失败：%2").arg(failed).arg(reason));
    if (!txDone.isEmpty())
        pumpTx();
}
