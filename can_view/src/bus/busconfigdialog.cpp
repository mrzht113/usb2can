#include "busconfigdialog.h"

#include "ethercatconfigwidget.h"
#include "rs485configwidget.h"

#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

BusConfigDialog::BusConfigDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("总线配置"));
    resize(980, 700);

    m_rs485 = new Rs485ConfigWidget;
    m_ethercat = new EtherCatConfigWidget;
    m_tabs = new QTabWidget;
    m_tabs->addTab(m_rs485, QStringLiteral("RS485"));
    m_tabs->addTab(m_ethercat, QStringLiteral("EtherCAT"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    auto *importBtn = buttons->addButton(QStringLiteral("导入…"), QDialogButtonBox::ActionRole);
    auto *exportBtn = buttons->addButton(QStringLiteral("导出…"), QDialogButtonBox::ActionRole);
    auto *resetBtn = buttons->addButton(QStringLiteral("恢复默认"), QDialogButtonBox::ResetRole);
    auto *applyBtn = buttons->addButton(QStringLiteral("下发到设备"), QDialogButtonBox::ActionRole);
    // U2C v2 已预留 SET_BUS_CONFIG 与 RS485/EtherCAT 功能位，固件和硬件接入后再启用
    applyBtn->setEnabled(false);
    applyBtn->setToolTip(QStringLiteral("设备固件尚未提供 RS485 / EtherCAT（功能位未报告）。配置会保存在上位机，接入硬件后可直接下发。"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs, 1);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &BusConfigDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(importBtn, &QPushButton::clicked, this, &BusConfigDialog::importFile);
    connect(exportBtn, &QPushButton::clicked, this, &BusConfigDialog::exportFile);
    connect(resetBtn, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), QStringLiteral("把 RS485 和 EtherCAT 配置都恢复为默认值？")) == QMessageBox::Yes)
            setConfig(BusConfig::defaults());
    });

    BusConfig c;
    c.load();
    setConfig(c);
}

void BusConfigDialog::setConfig(const BusConfig &c)
{
    m_rs485->setConfig(c.rs485);
    m_ethercat->setConfig(c.ethercat);
}

BusConfig BusConfigDialog::config() const
{
    BusConfig c;
    c.rs485 = m_rs485->config();
    c.ethercat = m_ethercat->config();
    return c;
}

void BusConfigDialog::importFile()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入总线配置"), QString(), QStringLiteral("总线配置 (*.json)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    QJsonParseError err;
    const QJsonDocument doc = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll(), &err) : QJsonDocument();
    if (!doc.isObject() || doc.object().value(QStringLiteral("format")).toString() != QLatin1String("usb2can-bus-config")) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("不是有效的总线配置文件：%1").arg(path));
        return;
    }
    setConfig(BusConfig::fromJson(doc.object()));
}

void BusConfigDialog::exportFile()
{
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出总线配置"), QStringLiteral("bus_config.json"),
                                                      QStringLiteral("总线配置 (*.json)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("无法写入 %1").arg(path));
        return;
    }
    f.write(QJsonDocument(config().toJson()).toJson(QJsonDocument::Indented));
}

void BusConfigDialog::accept()
{
    const BusConfig c = config();
    QStringList errors = BusUtil::validate(c.rs485);
    const int rsErrors = errors.size();
    errors += BusUtil::validate(c.ethercat);
    if (!errors.isEmpty()) {
        m_tabs->setCurrentIndex(rsErrors > 0 ? 0 : 1);
        QMessageBox::warning(this, windowTitle(), QStringLiteral("请修正以下问题：\n\n• ") + errors.join(QStringLiteral("\n• ")));
        return;
    }
    c.save();
    QDialog::accept();
}
