#pragma once

#include "candevice.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QSpinBox;

class DeviceManagerDialog : public QDialog
{
    Q_OBJECT
public:
    enum DeviceType { Virtual, Slcan, U2c, U2c2 };

    explicit DeviceManagerDialog(QWidget *parent = nullptr);

    // 用当前设备的配置填充对话框
    void setCurrent(DeviceType type, const CanDevice::Config &cfg);

    DeviceType deviceType() const;
    CanDevice::Config config() const;
    // 重新列出端口 / 设备（USB 插拔时由主窗口调用），保留当前选择
    void refreshPorts();

private:
    void updateEnabled();
    static QComboBox *makeBitrateCombo(const QList<int> &rates, int current);

    QComboBox *m_type;
    QComboBox *m_port;
    QComboBox *m_serialBaud;
    QComboBox *m_protocol;
    QComboBox *m_bitrate;
    QComboBox *m_dataBitrate;
    QComboBox *m_mode;
    QSpinBox *m_nominalSp;
    QSpinBox *m_dataSp;
    QLabel *m_portHint;
    QLabel *m_dataBitrateHint;
};
