#pragma once

#include "busconfig.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

class Rs485ConfigWidget : public QWidget
{
    Q_OBJECT
public:
    explicit Rs485ConfigWidget(QWidget *parent = nullptr);

    void setConfig(const Rs485Config &c);
    Rs485Config config() const;

private:
    QWidget *buildPhysical();
    QWidget *buildRaw();
    QWidget *buildModbus();
    QWidget *buildCustom();
    void addPollRow(const ModbusPoll &p);
    ModbusPoll pollAt(int row) const;
    void updateModbusPreview();
    void updateCustomPreview();
    void updateModeUi();

    // 物理层
    QSpinBox *m_channel;
    QComboBox *m_baud;
    QComboBox *m_dataBits;
    QComboBox *m_parity;
    QComboBox *m_stopBits;
    QCheckBox *m_termination;
    QSpinBox *m_deLead;
    QSpinBox *m_deLag;
    QComboBox *m_mode;
    QStackedWidget *m_pages;

    // 原始收发
    QComboBox *m_display;
    QComboBox *m_split;
    QSpinBox *m_splitTimeout;
    QSpinBox *m_splitLength;
    QLineEdit *m_delimiter;

    // Modbus
    QComboBox *m_modbusRole;
    QSpinBox *m_localAddress;
    QSpinBox *m_responseTimeout;
    QSpinBox *m_retries;
    QSpinBox *m_frameGap;
    QTableWidget *m_polls;
    QLabel *m_modbusPreview;

    // 私有协议
    QLineEdit *m_header;
    QLineEdit *m_trailer;
    QCheckBox *m_hasLength;
    QComboBox *m_lengthSize;
    QComboBox *m_lengthEndian;
    QComboBox *m_lengthCovers;
    QSpinBox *m_lengthAdjust;
    QComboBox *m_checksum;
    QComboBox *m_checkRange;
    QComboBox *m_checkEndian;
    QSpinBox *m_maxFrame;
    QLineEdit *m_samplePayload;
    QLabel *m_customFrame;
    QLineEdit *m_parseInput;
    QPlainTextEdit *m_parseResult;
};
