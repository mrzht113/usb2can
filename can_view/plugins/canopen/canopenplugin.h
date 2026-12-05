#pragma once

#include "canplugin.h"
#include "canviewhost.h"

#include <QObject>

// CANopen（CiA 301）协议插件：解析器 + 维护页（NMT / SDO / 0x1F50 升级）。
// 主程序不含任何 CANopen 代码，总线和维护窗口通过 CanViewHost 提供。
class CanOpenPlugin : public QObject, public CanViewProtocolPlugin, public CanViewHostAware
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)
    Q_INTERFACES(CanViewProtocolPlugin CanViewHostAware)

public:
    QString id() const override;
    QString name() const override;
    QString version() const override;
    QString description() const override;
    ProtocolDecoder *createDecoder() override;
    int idColumnWidth() const override;

    bool hasConfigPage() const override { return true; }
    QWidget *createConfigPage(QWidget *parent) override;
    void setCanViewHost(CanViewHost *host) override { m_host = host; }

private:
    CanViewHost *m_host = nullptr;
};
