#include "serialtransport.h"

SerialTransport::SerialTransport(const QString &portName, int baud, QObject *parent)
    : ByteTransport(parent)
{
    m_port.setPortName(portName);
    m_port.setBaudRate(baud);
    m_port.setDataBits(QSerialPort::Data8);
    m_port.setParity(QSerialPort::NoParity);
    m_port.setStopBits(QSerialPort::OneStop);
    m_port.setFlowControl(QSerialPort::NoFlowControl);

    connect(&m_port, &QSerialPort::readyRead, this, [this] { emit dataReceived(m_port.readAll()); });
    connect(&m_port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError err) {
        if (err == QSerialPort::NoError || err == QSerialPort::TimeoutError)
            return;
        const QString text = QStringLiteral("串口错误: %1").arg(m_port.errorString());
        emit errorOccurred(text);
        // ResourceError：串口所在的 USB 设备被拔出
        if (err == QSerialPort::ResourceError) {
            m_port.close();
            emit lost(text);
        }
    });
}

SerialTransport::~SerialTransport()
{
    close();
}

bool SerialTransport::open(QString *error)
{
    if (!m_port.open(QIODevice::ReadWrite)) {
        if (error)
            *error = QStringLiteral("无法打开串口 %1: %2").arg(m_port.portName(), m_port.errorString());
        return false;
    }
    // CDC ACM 设备通常要求 DTR 置位后才认为主机已连接
    m_port.setDataTerminalReady(true);
    return true;
}

void SerialTransport::close()
{
    if (m_port.isOpen())
        m_port.close();
}

bool SerialTransport::write(const QByteArray &data)
{
    return m_port.isOpen() && m_port.write(data) == data.size();
}

bool SerialTransport::waitForData(int timeoutMs)
{
    return m_port.isOpen() && m_port.waitForReadyRead(qMax(1, timeoutMs));
}

void SerialTransport::discardInput()
{
    if (m_port.isOpen()) {
        m_port.clear(QSerialPort::Input);
        m_port.readAll();
    }
}
