#pragma once

#include "busconfig.h"

#include <QDialog>

class EtherCatConfigWidget;
class QTabWidget;
class Rs485ConfigWidget;

class BusConfigDialog : public QDialog
{
    Q_OBJECT
public:
    explicit BusConfigDialog(QWidget *parent = nullptr);

    BusConfig config() const;

private:
    void setConfig(const BusConfig &c);
    void importFile();
    void exportFile();
    void accept() override;

    QTabWidget *m_tabs;
    Rs485ConfigWidget *m_rs485;
    EtherCatConfigWidget *m_ethercat;
};
