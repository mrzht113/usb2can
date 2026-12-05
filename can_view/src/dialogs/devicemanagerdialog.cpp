#include "devicemanagerdialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#ifdef HAVE_SERIALPORT
#include <QSerialPortInfo>
#endif
#ifdef HAVE_WINUSB
#include "u2c2device.h"
#endif

static QString rateText(int rate)
{
    if (rate >= 1000000 && rate % 1000000 == 0)
        return QStringLiteral("%1Mbps").arg(rate / 1000000);
    return QStringLiteral("%1kbps").arg(rate / 1000);
}

QComboBox *DeviceManagerDialog::makeBitrateCombo(const QList<int> &rates, int current)
{
    auto *combo = new QComboBox;
    for (int r : rates)
        combo->addItem(rateText(r), r);
    combo->setCurrentIndex(qMax(0, combo->findData(current)));
    return combo;
}

DeviceManagerDialog::DeviceManagerDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("设备管理"));
    setMinimumWidth(420);

    // 设备
    m_type = new QComboBox;
    m_type->addItem(QStringLiteral("虚拟设备 (仿真)"), Virtual);
#ifdef HAVE_SERIALPORT
#ifdef HAVE_WINUSB
    m_type->addItem(QStringLiteral("USB2CAN (U2C v2 原生USB)"), U2c2);
#endif
    m_type->addItem(QStringLiteral("USB2CAN (U2C 二进制协议)"), U2c);
    m_type->addItem(QStringLiteral("USB2CAN (SLCAN 串口)"), Slcan);
#endif

    m_port = new QComboBox;
    auto *refresh = new QPushButton(QStringLiteral("刷新"));
    auto *portRow = new QHBoxLayout;
    portRow->addWidget(m_port, 1);
    portRow->addWidget(refresh);

    m_serialBaud = new QComboBox;
    for (int b : {115200, 921600, 1000000, 2000000, 3000000})
        m_serialBaud->addItem(QString::number(b), b);
    m_serialBaud->setCurrentIndex(m_serialBaud->findData(2000000));

    m_portHint = new QLabel;
    m_portHint->setObjectName(QStringLiteral("hintLabel"));

    auto *devBox = new QGroupBox(QStringLiteral("设备"));
    auto *devForm = new QFormLayout(devBox);
    devForm->addRow(QStringLiteral("设备类型:"), m_type);
    devForm->addRow(QStringLiteral("串口:"), portRow);
    devForm->addRow(QStringLiteral("串口波特率:"), m_serialBaud);
    devForm->addRow(QString(), m_portHint);

    // 通道参数
    m_protocol = new QComboBox;
    m_protocol->addItem(QStringLiteral("CAN"), false);
    m_protocol->addItem(QStringLiteral("CANFD"), true);

    m_bitrate = makeBitrateCombo({10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000}, 500000);
    m_dataBitrate = makeBitrateCombo({1000000, 2000000, 4000000, 5000000}, 2000000);

    m_mode = new QComboBox;
    m_mode->addItem(QStringLiteral("正常模式"), CanDevice::Normal);
    m_mode->addItem(QStringLiteral("只听模式"), CanDevice::ListenOnly);
    m_mode->addItem(QStringLiteral("回环模式"), CanDevice::Loopback);

    auto *chBox = new QGroupBox(QStringLiteral("通道 0 参数"));
    auto *chForm = new QFormLayout(chBox);
    chForm->addRow(QStringLiteral("协议:"), m_protocol);
    chForm->addRow(QStringLiteral("仲裁域波特率:"), m_bitrate);
    m_dataBitrateHint = new QLabel;
    m_dataBitrateHint->setObjectName(QStringLiteral("hintLabel"));
    auto *dataRow = new QHBoxLayout;
    dataRow->addWidget(m_dataBitrate, 1);
    dataRow->addWidget(m_dataBitrateHint);
    chForm->addRow(QStringLiteral("数据域波特率:"), dataRow);
    chForm->addRow(QStringLiteral("工作模式:"), m_mode);

    // 采样点：U2C 设备按波特率和采样点自行计算位时序
    auto makeSp = [](int value) {
        auto *spin = new QSpinBox;
        spin->setRange(500, 950);
        spin->setSingleStep(25);
        spin->setValue(value);
        spin->setSuffix(QStringLiteral(" ‰"));
        return spin;
    };
    m_nominalSp = makeSp(875);
    m_dataSp = makeSp(750);
    auto *spRow = new QHBoxLayout;
    spRow->addWidget(new QLabel(QStringLiteral("仲裁域")));
    spRow->addWidget(m_nominalSp, 1);
    spRow->addWidget(new QLabel(QStringLiteral("数据域")));
    spRow->addWidget(m_dataSp, 1);
    chForm->addRow(QStringLiteral("采样点:"), spRow);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("打开设备"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(devBox);
    layout->addWidget(chBox);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(refresh, &QPushButton::clicked, this, &DeviceManagerDialog::refreshPorts);
    connect(m_type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DeviceManagerDialog::refreshPorts);
    connect(m_protocol, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DeviceManagerDialog::updateEnabled);

    refreshPorts();
    updateEnabled();
}

void DeviceManagerDialog::refreshPorts()
{
    const QString previous = m_port->currentData().toString();
    m_port->clear();
#ifdef HAVE_WINUSB
    if (deviceType() == U2c2) {
        for (const auto &dev : U2c2Device::availableDevices()) {
            m_port->addItem(dev.second, dev.first);
            m_port->setItemData(m_port->count() - 1, dev.first, Qt::ToolTipRole);
        }
        const int idx = m_port->findData(previous);
        if (idx >= 0)
            m_port->setCurrentIndex(idx);
        updateEnabled();
        return;
    }
#endif
#ifdef HAVE_SERIALPORT
    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts()) {
        // 多个 USB2CAN 的描述和 VID/PID 可能完全一样，靠序列号区分
        QString label = info.portName();
        if (!info.description().isEmpty())
            label += QStringLiteral("  %1").arg(info.description());
        if (!info.serialNumber().isEmpty())
            label += QStringLiteral("  [SN %1]").arg(info.serialNumber());
        m_port->addItem(label, info.portName());

        QString tip = QStringLiteral("%1\n描述: %2\n厂商: %3\n序列号: %4")
                          .arg(info.portName(), info.description(), info.manufacturer(), info.serialNumber());
        if (info.hasVendorIdentifier() && info.hasProductIdentifier())
            tip += QStringLiteral("\nVID:PID = %1:%2")
                       .arg(info.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                       .arg(info.productIdentifier(), 4, 16, QLatin1Char('0'));
        m_port->setItemData(m_port->count() - 1, tip, Qt::ToolTipRole);
    }
#endif
    const int idx = m_port->findData(previous);
    if (idx >= 0)
        m_port->setCurrentIndex(idx);
    updateEnabled();
}

void DeviceManagerDialog::updateEnabled()
{
    const bool serial = deviceType() == Slcan || deviceType() == U2c || deviceType() == U2c2;
    m_port->setEnabled(serial);
    m_serialBaud->setEnabled(deviceType() == Slcan); // CDC 虚拟串口忽略波特率，仅 SLCAN 转接器可能需要
    m_nominalSp->setEnabled(deviceType() == U2c || deviceType() == U2c2);
    m_dataSp->setEnabled(deviceType() == U2c || deviceType() == U2c2);
    // 数据域波特率随时可改，只有协议为 CANFD 时才下发给设备
    m_dataBitrateHint->setText(m_protocol->currentData().toBool() ? QString() : QStringLiteral("仅 CANFD 协议生效"));

    if (!serial)
        m_portHint->setText(QStringLiteral("虚拟设备会模拟总线上的周期报文，无需硬件"));
    else if (m_port->count() == 0)
        m_portHint->setText(deviceType() == U2c2 ? QStringLiteral("未检测到 U2C v2 设备（固件需工作在 U2C v2 模式），连接后点击刷新")
                                                 : QStringLiteral("未检测到串口，请连接 USB2CAN 后点击刷新"));
    else if (deviceType() == U2c2)
        m_portHint->setText(QStringLiteral("WinUSB 批量传输：发送确认、信用流控、微秒时间戳和总线状态"));
    else if (deviceType() == U2c)
        m_portHint->setText(QStringLiteral("自研固件：设备自动计算位时序，支持发送确认、微秒时间戳和总线状态"));
    else
        m_portHint->setText(QStringLiteral("SLCAN 协议不支持回环命令，回环模式将按正常模式打开"));

    if (auto *box = findChild<QDialogButtonBox *>())
        box->button(QDialogButtonBox::Ok)->setEnabled(!serial || m_port->count() > 0);
}

void DeviceManagerDialog::setCurrent(DeviceType type, const CanDevice::Config &cfg)
{
    auto select = [](QComboBox *combo, const QVariant &value) {
        const int idx = combo->findData(value);
        if (idx >= 0)
            combo->setCurrentIndex(idx);
    };
    select(m_type, int(type));
    select(m_port, cfg.port);
    select(m_serialBaud, cfg.serialBaud);
    select(m_protocol, cfg.fd);
    select(m_bitrate, cfg.bitrate);
    select(m_dataBitrate, cfg.dataBitrate);
    select(m_mode, int(cfg.mode));
    m_nominalSp->setValue(cfg.nominalSp);
    m_dataSp->setValue(cfg.dataSp);
    updateEnabled();
}

DeviceManagerDialog::DeviceType DeviceManagerDialog::deviceType() const
{
    return DeviceType(m_type->currentData().toInt());
}

CanDevice::Config DeviceManagerDialog::config() const
{
    CanDevice::Config cfg;
    cfg.port = m_port->currentData().toString();
    cfg.serialBaud = m_serialBaud->currentData().toInt();
    cfg.fd = m_protocol->currentData().toBool();
    cfg.bitrate = m_bitrate->currentData().toInt();
    cfg.dataBitrate = m_dataBitrate->currentData().toInt();
    cfg.mode = CanDevice::Mode(m_mode->currentData().toInt());
    cfg.nominalSp = m_nominalSp->value();
    cfg.dataSp = m_dataSp->value();
    return cfg;
}
