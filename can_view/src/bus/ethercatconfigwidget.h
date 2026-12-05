#pragma once

#include "busconfig.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

// EtherCAT：主站（PC 网卡扫描/驱动从站）与从站（开发板 + ESC 芯片）两套参数，暂不绑定实现
class EtherCatConfigWidget : public QWidget
{
    Q_OBJECT
public:
    explicit EtherCatConfigWidget(QWidget *parent = nullptr);

    void setConfig(const EtherCatConfig &c);
    EtherCatConfig config() const;

private:
    QWidget *buildMaster();
    QWidget *buildSlave();
    void refreshAdapters();
    void addSlaveRow(const EcSlave &s);
    void addPdoRow(const EcPdoEntry &p);
    void updateSyncManagers();

    // 主站
    QComboBox *m_adapter;
    QSpinBox *m_cycle;
    QCheckBox *m_dc;
    QSpinBox *m_dcShift;
    QComboBox *m_targetState;
    QSpinBox *m_stateTimeout;
    QSpinBox *m_watchdog;
    QTableWidget *m_slaves;

    // 从站
    QSpinBox *m_alias;
    QLineEdit *m_vendor;
    QLineEdit *m_product;
    QLineEdit *m_revision;
    QLineEdit *m_serial;
    QLineEdit *m_deviceName;
    QComboBox *m_syncMode;
    QSpinBox *m_sync0;
    QTableWidget *m_sm;
    QTableWidget *m_pdo;
    QLabel *m_pdoSummary;
};
