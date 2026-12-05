#pragma once

#include "bytetransport.h"

#include <QSerialPort>

class SerialTransport : public ByteTransport
{
    Q_OBJECT
public:
    SerialTransport(const QString &portName, int baud, QObject *parent = nullptr);
    ~SerialTransport() override;

    bool open(QString *error) override;
    void close() override;
    bool isOpen() const override { return m_port.isOpen(); }
    bool write(const QByteArray &data) override;
    bool waitForData(int timeoutMs) override;
    void discardInput() override;

private:
    QSerialPort m_port;
};
