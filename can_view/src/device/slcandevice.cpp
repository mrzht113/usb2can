#include "slcandevice.h"

SlcanDevice::SlcanDevice(QObject *parent)
    : CanDevice(parent)
{
    connect(&m_port, &QSerialPort::readyRead, this, &SlcanDevice::onReadyRead);
    connect(&m_port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError err) {
        if (err == QSerialPort::NoError)
            return;
        const QString text = QStringLiteral("串口错误: %1").arg(m_port.errorString());
        emit errorOccurred(text);
        // ResourceError：串口所在的 USB 设备被拔出
        if (err == QSerialPort::ResourceError) {
            close();
            emit deviceLost(text);
        }
    });
}

SlcanDevice::~SlcanDevice()
{
    close();
}

int SlcanDevice::bitrateCode(int bitrate)
{
    switch (bitrate) {
    case 10000: return 0;
    case 20000: return 1;
    case 50000: return 2;
    case 100000: return 3;
    case 125000: return 4;
    case 250000: return 5;
    case 500000: return 6;
    case 800000: return 7;
    case 1000000: return 8;
    default: return -1;
    }
}

int SlcanDevice::dataBitrateCode(int bitrate)
{
    switch (bitrate) {
    case 1000000: return 1;
    case 2000000: return 2;
    case 4000000: return 4;
    case 5000000: return 5;
    default: return -1;
    }
}

void SlcanDevice::writeCommand(const QByteArray &cmd)
{
    const QByteArray line = cmd + '\r';
    m_port.write(line);
    m_port.waitForBytesWritten(100);
    emit rawTraffic(true, line);
}

bool SlcanDevice::open(const Config &cfg)
{
    m_cfg = cfg;

    const int code = bitrateCode(cfg.bitrate);
    if (code < 0) {
        emit errorOccurred(QStringLiteral("SLCAN 不支持仲裁域波特率 %1").arg(cfg.bitrate));
        return false;
    }
    const int dcode = cfg.fd ? dataBitrateCode(cfg.dataBitrate) : 0;
    if (dcode < 0) {
        emit errorOccurred(QStringLiteral("SLCAN 不支持数据域波特率 %1").arg(cfg.dataBitrate));
        return false;
    }

    m_port.setPortName(cfg.port);
    m_port.setBaudRate(cfg.serialBaud);
    m_port.setDataBits(QSerialPort::Data8);
    m_port.setParity(QSerialPort::NoParity);
    m_port.setStopBits(QSerialPort::OneStop);
    m_port.setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port.open(QIODevice::ReadWrite)) {
        emit errorOccurred(QStringLiteral("无法打开串口 %1: %2").arg(cfg.port, m_port.errorString()));
        return false;
    }

    m_buffer.clear();
    writeCommand("C"); // 先关闭通道，确保处于可配置状态
    writeCommand("V"); // 查询固件版本，回应会显示在串口报文里
    writeCommand("S" + QByteArray::number(code));
    if (cfg.fd)
        writeCommand("Y" + QByteArray::number(dcode));
    // SLCAN 标准没有回环命令，回环模式按正常模式打开
    writeCommand(cfg.mode == ListenOnly ? "L" : "O");

    startClock();
    return true;
}

void SlcanDevice::close()
{
    if (!m_port.isOpen())
        return;
    writeCommand("C");
    m_port.close();
}

bool SlcanDevice::send(const CanFrame &frame)
{
    if (!m_port.isOpen())
        return false;
    if (m_cfg.mode == ListenOnly) {
        emit errorOccurred(QStringLiteral("只听模式下不能发送"));
        return false;
    }

    char type;
    if (frame.fd)
        type = frame.brs ? 'b' : 'd';
    else
        type = frame.remote ? 'r' : 't';
    if (frame.extended)
        type = char(type - 'a' + 'A');

    const int len = frame.data.size();
    const int dlc = frame.fd ? CanUtil::lenToDlc(len) : qMin(len, 8);

    QByteArray cmd;
    cmd.append(type);
    cmd.append(QByteArray::number(frame.id, 16).rightJustified(frame.extended ? 8 : 3, '0').toUpper());
    cmd.append(QByteArray::number(dlc, 16).toUpper());
    if (!frame.remote)
        cmd.append(frame.data.toHex().toUpper());
    cmd.append('\r');

    if (m_port.write(cmd) != cmd.size())
        return false;
    emit rawTraffic(true, cmd);
    return true;
}

void SlcanDevice::onReadyRead()
{
    m_buffer.append(m_port.readAll());

    QVector<CanFrame> frames;
    int start = 0;
    for (int i = 0; i < m_buffer.size(); ++i) {
        const char c = m_buffer.at(i);
        if (c != '\r' && c != '\a')
            continue;
        if (c == '\a')
            emit errorOccurred(QStringLiteral("设备返回错误 (BELL)"));
        const QByteArray line = m_buffer.mid(start, i - start);
        start = i + 1;
        emit rawTraffic(false, line + c);

        CanFrame f;
        if (parseLine(line, f))
            frames.append(f);
    }
    m_buffer.remove(0, start);
    if (m_buffer.size() > 4096) // 防止垃圾数据无限堆积
        m_buffer.clear();

    if (!frames.isEmpty())
        emit framesReceived(frames);
}

bool SlcanDevice::parseLine(const QByteArray &line, CanFrame &f) const
{
    if (line.isEmpty())
        return false;

    const char type = line.at(0);
    if (!QByteArray("tTrRdDbB").contains(type))
        return false; // z/Z 发送应答、版本号等

    f.extended = (type >= 'A' && type <= 'Z');
    f.remote = (type == 'r' || type == 'R');
    f.fd = (type == 'd' || type == 'D' || type == 'b' || type == 'B');
    f.brs = (type == 'b' || type == 'B');

    const int idLen = f.extended ? 8 : 3;
    if (line.size() < 1 + idLen + 1)
        return false;

    bool ok = false;
    f.id = line.mid(1, idLen).toUInt(&ok, 16);
    if (!ok)
        return false;
    const int dlc = line.mid(1 + idLen, 1).toInt(&ok, 16);
    if (!ok)
        return false;

    const int len = f.fd ? CanUtil::dlcToLen(dlc) : qMin(dlc, 8);
    if (!f.remote) {
        const int pos = 2 + idLen;
        if (line.size() < pos + len * 2)
            return false;
        f.data = QByteArray::fromHex(line.mid(pos, len * 2));
    } else {
        f.data = QByteArray(len, 0);
    }

    f.timestampUs = nowUs();
    f.sysTime = QDateTime::currentDateTime();
    f.channel = 0;
    f.tx = false;
    return true;
}
