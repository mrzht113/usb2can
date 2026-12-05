#pragma once

#include "canplugin.h"

#include <QObject>

// SAE J1939 协议插件。
class J1939Plugin : public QObject, public CanViewProtocolPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)
    Q_INTERFACES(CanViewProtocolPlugin)

public:
    QString id() const override;
    QString name() const override;
    QString version() const override;
    QString description() const override;
    ProtocolDecoder *createDecoder() override;
};
