#include "pluginpage.h"

#include "pluginmanager.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

bool PluginPage::show(QWidget *parent, const QString &pluginId)
{
    // 主程序支持停靠页（当前实现）时优先用它：报文表格仍然可见
    if (CanViewHost *host = PluginManager::instance().host()) {
        if (host->openPluginPage(pluginId))
            return true;
    }

    const PluginManager::Entry *entry = PluginManager::instance().find(pluginId);
    if (!entry || !entry->iface || !entry->hasConfigPage)
        return false;

    QWidget *page = entry->iface->createConfigPage(parent);
    if (!page) {
        QMessageBox::information(parent, QStringLiteral("插件"),
                                 QStringLiteral("插件“%1”声明了配置页，但没有创建出来。").arg(entry->name));
        return false;
    }

    QDialog dialog(parent);
    dialog.setWindowTitle(entry->name);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(page, 1);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
    return true;
}
