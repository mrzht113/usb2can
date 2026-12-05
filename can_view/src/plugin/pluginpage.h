#pragma once

#include <QString>

class QWidget;

// 打开协议插件的配置页（“插件配置”对话框和“插件”菜单共用）。
// 返回 false：插件不存在、没有配置页，或插件的 createConfigPage() 返回空。
namespace PluginPage {

bool show(QWidget *parent, const QString &pluginId);

} // namespace PluginPage
