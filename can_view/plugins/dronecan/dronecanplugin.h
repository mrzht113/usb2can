#pragma once

#include "canplugin.h"

#include <QObject>

// DroneCAN / UAVCAN v0 协议插件。
class DroneCanPlugin : public QObject, public CanViewProtocolPlugin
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
