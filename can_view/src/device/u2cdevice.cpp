#include "u2cdevice.h"

#include "serialtransport.h"
#include "u2c_proto.h"

#include <QElapsedTimer>

#include <cstring>

static_assert(sizeof(u2c_frame_t) == 12, "u2c_frame_t layout");
static_assert(sizeof(u2c_tx_event_t) == 8, "u2c_tx_event_t layout");
static_assert(sizeof(u2c_info_t) == 68, "u2c_info_t layout");
static_assert(sizeof(u2c_bittiming_req_t) == 32, "u2c_bittiming_req_t layout");
static_assert(sizeof(u2c_status_t) == 28, "u2c_status_t layout");

template<typename T>
static QByteArray toBytes(const T &value)
{
    return QByteArray(reinterpret_cast<const char *>(&value), int(sizeof(T)));
}

// 兼容规则：新版本设备的载荷可能更长（多出的字段忽略），老版本可能更短（缺的字段为 0）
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

static QString statusText(int st)
{
    switch (st) {
    case U2C_ST_OK: return QStringLiteral("成功");
    case U2C_ST_UNSUPPORTED: return QStringLiteral("设备不支持该命令");
    case U2C_ST_INVALID_PARAM: return QStringLiteral("参数无效");
    case U2C_ST_BAD_STATE: return QStringLiteral("当前状态不允许");
    case U2C_ST_BAD_CHANNEL: return QStringLiteral("通道号无效");
    case U2C_ST_HW_ERROR: return QStringLiteral("硬件错误");
    case U2C_ST_BAD_LENGTH: return QStringLiteral("数据长度错误");
    default: return QStringLiteral("未知错误 %1").arg(st);
    }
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

U2cDevice::U2cDevice(QObject *parent)
    : CanDevice(parent)
{
}

U2cDevice::~U2cDevice()
{
    close();
}

QString U2cDevice::name() const
{
    return m_info.name.isEmpty() ? QStringLiteral("USB2CAN(U2C)") : QStringLiteral("%1 (U2C)").arg(m_info.name);
}

QStringList U2cDevice::infoLines() const
{
    if (m_info.protoVersion == 0)
        return {};
    QStringList lines;
    lines << QStringLiteral("固件: v%1.%2  硬件: v%3")
                 .arg(m_info.fwVersion >> 8).arg(m_info.fwVersion & 0xFF).arg(m_info.hwVersion);
    lines << QStringLiteral("序列号: %1").arg(m_info.serial);
    lines << QStringLiteral("协议: U2C v%1.%2  通道数: %3")
                 .arg(m_info.protoVersion >> 8).arg(m_info.protoVersion & 0xFF).arg(m_info.channels);
    lines << QStringLiteral("CAN时钟: %1 MHz").arg(m_info.canClock / 1e6, 0, 'g', 4);
    if (!m_timingText.isEmpty())
        lines << m_timingText.split(QLatin1Char('\n'));
    return lines;
}

QByteArray U2cDevice::buildPacket(quint8 type, quint8 seq, const QByteArray &payload) const
{
    QByteArray p;
    p.reserve(int(U2C_OVERHEAD) + payload.size());
    p.append(char(U2C_SOF));
    p.append(char(type));
    p.append(char(seq));
    p.append('\0');
    p.append(char(payload.size() & 0xFF));
    p.append(char((payload.size() >> 8) & 0xFF));
    p.append(payload);
    const quint16 crc = u2c_crc16(0xFFFF, reinterpret_cast<const uint8_t *>(p.constData()) + 1, uint32_t(p.size() - 1));
    p.append(char(crc & 0xFF));
    p.append(char(crc >> 8));
    return p;
}

void U2cDevice::writePacket(quint8 type, quint8 seq, const QByteArray &payload)
{
    if (!m_transport)
        return;
    const QByteArray p = buildPacket(type, seq, payload);
    if (m_transport->write(p))
        emit rawTraffic(true, p);
}

bool U2cDevice::transact(quint8 type, const QByteArray &payload, quint8 expectType, QByteArray *reply, int timeoutMs)
{
    const quint8 seq = m_seq++;
    m_waiting = true;
    m_waitType = expectType;
    m_waitSeq = seq;
    m_waitDone = false;
    m_waitReply.clear();

    writePacket(type, seq, payload);

    QElapsedTimer timer;
    timer.start();
    while (!m_waitDone && timer.elapsed() < timeoutMs) {
        if (!m_transport->waitForData(int(timeoutMs - timer.elapsed())))
            break;
    }
    m_waiting = false;
    if (m_waitDone && reply)
        *reply = m_waitReply;
    return m_waitDone;
}

bool U2cDevice::command(quint8 type, const QByteArray &payload, QByteArray *extra, QString *error)
{
    QByteArray reply;
    if (!transact(type, payload, U2C_EVT_ACK, &reply)) {
        *error = QStringLiteral("设备无应答");
        return false;
    }
    const u2c_ack_t ack = fromBytes<u2c_ack_t>(reply);
    if (ack.status != U2C_ST_OK) {
        *error = statusText(ack.status);
        return false;
    }
    if (extra)
        *extra = reply.mid(int(sizeof(u2c_ack_t)));
    return true;
}

void U2cDevice::fail(const QString &message)
{
    emit errorOccurred(message);
    if (m_transport) {
        m_transport->close();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
}

bool U2cDevice::open(const Config &cfg)
{
    close();
    m_cfg = cfg;
    m_rx.clear();
    m_info = Info();
    m_timingText.clear();
    m_lastTs = 0;
    m_tsHigh = 0;

    m_transport = new SerialTransport(cfg.port, cfg.serialBaud, this);
    connect(m_transport, &ByteTransport::dataReceived, this, &U2cDevice::onData);
    connect(m_transport, &ByteTransport::errorOccurred, this, &CanDevice::errorOccurred);
    connect(m_transport, &ByteTransport::lost, this, &CanDevice::deviceLost);

    QString error;
    if (!m_transport->open(&error)) {
        fail(error);
        return false;
    }
    m_transport->discardInput();

    // 1. 设备信息与版本检查
    QByteArray reply;
    if (!transact(U2C_CMD_GET_INFO, QByteArray(), U2C_EVT_INFO, &reply)) {
        fail(QStringLiteral("设备未响应 U2C 协议。请确认固件工作在 U2C 模式（SLCAN 固件请选择“USB2CAN (SLCAN 串口)”）"));
        return false;
    }
    const u2c_info_t info = fromBytes<u2c_info_t>(reply);
    m_info.protoVersion = info.proto_version;
    m_info.fwVersion = info.fw_version;
    m_info.hwVersion = info.hw_version;
    m_info.channels = info.channel_count;
    m_info.txQueueDepth = info.tx_queue_depth;
    m_info.features = info.features;
    m_info.canClock = info.can_clock_hz;
    m_info.maxNominalBitrate = info.max_nominal_bitrate;
    m_info.maxDataBitrate = info.max_data_bitrate;
    m_info.maxPayload = qBound(64, int(info.max_payload), int(U2C_MAX_PAYLOAD));
    m_info.serial = QString::fromLatin1(info.serial, int(qstrnlen(info.serial, sizeof(info.serial))));
    m_info.name = QString::fromLatin1(info.name, int(qstrnlen(info.name, sizeof(info.name))));
    m_window = qBound(1, m_info.txQueueDepth / 2, 64); // 留一半余量给设备队列

    if ((m_info.protoVersion >> 8) != U2C_PROTO_VERSION_MAJOR) {
        fail(QStringLiteral("设备协议版本 v%1.%2 与上位机 v%3.%4 不兼容，请升级固件或上位机")
                 .arg(m_info.protoVersion >> 8).arg(m_info.protoVersion & 0xFF)
                 .arg(U2C_PROTO_VERSION_MAJOR).arg(U2C_PROTO_VERSION_MINOR));
        return false;
    }
    if (cfg.fd && !(m_info.features & U2C_FEAT_CANFD)) {
        fail(QStringLiteral("设备不支持 CANFD"));
        return false;
    }

    // 上次异常退出时通道可能还开着
    u2c_channel_req_t ch{};
    command(U2C_CMD_CLOSE, toBytes(ch), nullptr, &error);

    // 2. 位时序：只给波特率和采样点，由设备按自己的时钟计算
    u2c_bittiming_req_t bt{};
    bt.channel = 0;
    bt.nominal_bitrate = quint32(cfg.bitrate);
    bt.nominal_sp = quint16(cfg.nominalSp);
    bt.data_bitrate = cfg.fd ? quint32(cfg.dataBitrate) : 0;
    bt.data_sp = quint16(cfg.dataSp);
    QByteArray extra;
    if (!command(U2C_CMD_SET_BITTIMING, toBytes(bt), &extra, &error)) {
        fail(QStringLiteral("设置波特率失败：%1（设备时钟 %2 MHz 可能无法精确产生该波特率）")
                 .arg(error).arg(m_info.canClock / 1e6, 0, 'g', 4));
        return false;
    }
    const u2c_bittiming_result_t res = fromBytes<u2c_bittiming_result_t>(extra);
    m_timingText = QStringLiteral("仲裁域: %1bps 采样点 %2%  (分频 %3, %4+%5 tq)")
                       .arg(rateText(res.nominal_bitrate)).arg(res.nominal_sp / 10.0, 0, 'f', 1)
                       .arg(res.nominal.prescaler).arg(1 + res.nominal.seg1).arg(res.nominal.seg2);
    if (cfg.fd)
        m_timingText += QStringLiteral("\n数据域: %1bps 采样点 %2%  (分频 %3, %4+%5 tq)")
                            .arg(rateText(res.data_bitrate)).arg(res.data_sp / 10.0, 0, 'f', 1)
                            .arg(res.data.prescaler).arg(1 + res.data.seg1).arg(res.data.seg2);

    // 3. 打开通道
    u2c_open_req_t req{};
    req.channel = 0;
    switch (cfg.mode) {
    case ListenOnly: req.mode = U2C_MODE_LISTEN_ONLY; break;
    case Loopback: req.mode = U2C_MODE_LOOPBACK_INT; break;
    default: req.mode = U2C_MODE_NORMAL; break;
    }
    req.flags = U2C_OPEN_TX_EVENTS | (cfg.fd ? U2C_OPEN_FD : 0);
    if (!command(U2C_CMD_OPEN, toBytes(req), nullptr, &error)) {
        fail(QStringLiteral("打开通道失败：%1").arg(error));
        return false;
    }

    startClock();
    m_open = true;
    return true;
}

void U2cDevice::close()
{
    if (m_transport) {
        if (m_open) {
            u2c_channel_req_t ch{};
            QString error;
            command(U2C_CMD_CLOSE, toBytes(ch), nullptr, &error);
        }
        m_transport->close();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    m_open = false;
    m_txQueue.clear();
    m_inflight.clear();
}

bool U2cDevice::send(const CanFrame &frame)
{
    if (!m_open)
        return false;
    if (m_cfg.mode == ListenOnly) {
        emit errorOccurred(QStringLiteral("只听模式下不能发送"));
        return false;
    }
    if (m_txQueue.size() >= 10000) {
        emit errorOccurred(QStringLiteral("发送队列已满（%1 帧未发出），请检查总线是否有其它节点应答").arg(pendingTx()));
        return false;
    }
    m_txQueue.enqueue(frame);
    pumpTx();
    return true;
}

void U2cDevice::pumpTx()
{
    if (!m_open || m_txQueue.isEmpty())
        return;

    QByteArray payload;
    while (!m_txQueue.isEmpty() && m_inflight.size() < m_window) {
        const CanFrame &f = m_txQueue.head();
        const int dataLen = f.remote ? 0 : f.data.size();
        if (payload.size() + int(sizeof(u2c_frame_t)) + dataLen > m_info.maxPayload) {
            writePacket(U2C_CMD_TX_FRAMES, m_seq++, payload);
            payload.clear();
        }

        while (m_inflight.contains(m_nextHandle) || m_nextHandle == 0)
            ++m_nextHandle;
        const quint8 handle = m_nextHandle++;

        u2c_frame_t h{};
        h.id = f.id;
        h.flags = (f.extended ? U2C_FRAME_EXT : 0) | (f.remote ? U2C_FRAME_RTR : 0)
                | (f.fd ? U2C_FRAME_FD : 0) | (f.brs ? U2C_FRAME_BRS : 0);
        h.channel = quint8(f.channel);
        h.dlc = quint8(f.fd ? CanUtil::lenToDlc(f.data.size()) : qMin(int(f.data.size()), 8));
        h.handle = handle;
        payload.append(toBytes(h));
        if (!f.remote)
            payload.append(f.data.left(int(u2c_dlc_to_len(h.dlc))));

        m_inflight.insert(handle, m_txQueue.dequeue());
    }
    if (!payload.isEmpty())
        writePacket(U2C_CMD_TX_FRAMES, m_seq++, payload);
}

quint64 U2cDevice::extendTimestamp(quint32 us)
{
    // 设备时间戳 32 位微秒，约 71 分钟回绕一次
    if (us < m_lastTs && (m_lastTs - us) > 0x80000000u)
        m_tsHigh += quint64(1) << 32;
    m_lastTs = us;
    return m_tsHigh | us;
}

void U2cDevice::onData(const QByteArray &data)
{
    m_rx.append(data);
    for (;;) {
        const int sof = m_rx.indexOf(char(U2C_SOF));
        if (sof < 0) {
            m_rx.clear();
            return;
        }
        if (sof > 0)
            m_rx.remove(0, sof);
        if (m_rx.size() < int(U2C_HEADER_SIZE))
            return;

        const int len = quint8(m_rx[4]) | (quint8(m_rx[5]) << 8);
        if (len > int(U2C_MAX_PAYLOAD)) {
            m_rx.remove(0, 1);
            continue;
        }
        const int total = int(U2C_OVERHEAD) + len;
        if (m_rx.size() < total)
            return;

        const quint16 crc = u2c_crc16(0xFFFF, reinterpret_cast<const uint8_t *>(m_rx.constData()) + 1, uint32_t(U2C_HEADER_SIZE - 1 + len));
        const quint16 got = quint8(m_rx[int(U2C_HEADER_SIZE) + len]) | (quint8(m_rx[int(U2C_HEADER_SIZE) + len + 1]) << 8);
        if (crc != got) {
            ++m_crcErrors;
            m_rx.remove(0, 1);
            continue;
        }

        const QByteArray packet = m_rx.left(total);
        m_rx.remove(0, total);
        emit rawTraffic(false, packet);
        handlePacket(quint8(packet[1]), quint8(packet[2]), packet.mid(int(U2C_HEADER_SIZE), len));
    }
}

void U2cDevice::handlePacket(quint8 type, quint8 seq, const QByteArray &payload)
{
    if (m_waiting && type == m_waitType && seq == m_waitSeq) {
        m_waitReply = payload;
        m_waitDone = true;
        return;
    }

    switch (type) {
    case U2C_EVT_RX_FRAMES:
        handleRxFrames(payload);
        break;
    case U2C_EVT_TX_EVENTS:
        handleTxEvents(payload);
        break;
    case U2C_EVT_STATUS:
        handleStatus(payload);
        break;
    case U2C_EVT_ACK: {
        const u2c_ack_t ack = fromBytes<u2c_ack_t>(payload);
        if (ack.status != U2C_ST_OK)
            emit errorOccurred(QStringLiteral("命令 0x%1 失败：%2").arg(ack.cmd, 2, 16, QLatin1Char('0')).arg(statusText(ack.status)));
        break;
    }
    default:
        break; // 未知类型：新版本设备的扩展，忽略
    }
}

void U2cDevice::handleRxFrames(const QByteArray &payload)
{
    QVector<CanFrame> frames;
    const QDateTime now = QDateTime::currentDateTime();
    int pos = 0;
    while (pos + int(sizeof(u2c_frame_t)) <= payload.size()) {
        const u2c_frame_t h = fromBytes<u2c_frame_t>(payload, pos);
        const int len = int(u2c_frame_data_len(&h));
        if (pos + int(sizeof(u2c_frame_t)) + len > payload.size())
            break;

        CanFrame f;
        f.id = h.id;
        f.extended = h.flags & U2C_FRAME_EXT;
        f.remote = h.flags & U2C_FRAME_RTR;
        f.fd = h.flags & U2C_FRAME_FD;
        f.brs = h.flags & U2C_FRAME_BRS;
        f.tx = h.flags & U2C_FRAME_SELF;   // 板上协议节点（CANopen / Cyphal）自己发出的帧
        f.channel = h.channel;
        f.timestampUs = extendTimestamp(h.timestamp_us);
        f.sysTime = now;
        f.data = f.remote ? QByteArray(qMin(int(h.dlc), 8), '\0') : payload.mid(pos + int(sizeof(u2c_frame_t)), len);
        frames.append(f);
        pos += int(sizeof(u2c_frame_t)) + len;
    }
    if (!frames.isEmpty())
        emit framesReceived(frames);
}

void U2cDevice::handleTxEvents(const QByteArray &payload)
{
    QVector<CanFrame> frames;
    const QDateTime now = QDateTime::currentDateTime();
    int failed = 0;
    QString reason;

    for (int pos = 0; pos + int(sizeof(u2c_tx_event_t)) <= payload.size(); pos += int(sizeof(u2c_tx_event_t))) {
        const u2c_tx_event_t ev = fromBytes<u2c_tx_event_t>(payload, pos);
        auto it = m_inflight.find(ev.handle);
        if (it == m_inflight.end())
            continue;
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
        frames.append(f);
    }

    if (!frames.isEmpty())
        emit framesReceived(frames);
    if (failed > 0)
        emit errorOccurred(QStringLiteral("%1 帧发送失败：%2").arg(failed).arg(reason));
    pumpTx();
}

void U2cDevice::handleStatus(const QByteArray &payload)
{
    const u2c_status_t st = fromBytes<u2c_status_t>(payload);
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
    emit busStatusChanged(s);
}
