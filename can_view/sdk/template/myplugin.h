#pragma once

// 最小插件模板：复制整个 template 目录改名字就能开始写自己的协议。
// 关键点只有三处：
//   1. 继承 QObject + CanViewProtocolPlugin；
//   2. Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)；
//   3. Q_INTERFACES(CanViewProtocolPlugin)。

#include "canplugin.h"

#include <QObject>

class MyProtocolPlugin : public QObject, public CanViewProtocolPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)
    Q_INTERFACES(CanViewProtocolPlugin)

public:
    // 稳定 id：保存配置用，只允许小写字母/数字/下划线，发布后不要改
    QString id() const override { return QStringLiteral("example"); }
    // 显示在“协议”下拉框
    QString name() const override { return QStringLiteral("示例协议"); }
    QString version() const override { return QStringLiteral("1.0"); }
    QString description() const override
    {
        return QStringLiteral("这是一个最小示例：ID 0x321 的标准帧，前 4 字节按小端当成计数器显示。");
    }

    ProtocolDecoder *createDecoder() override;

    // 可选的界面参数：
    // int idColumnWidth() const override { return 300; }
    // bool hasConfigPage() const override { return true; }
    // QWidget *createConfigPage(QWidget *parent) override;
};
