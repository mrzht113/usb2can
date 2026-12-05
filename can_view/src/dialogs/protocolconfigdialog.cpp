#include "protocolconfigdialog.h"

#include "pluginmanager.h"
#include "pluginpage.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

static QString hexText(quint32 v)
{
    return QString::number(v, 16).toUpper();
}

static bool parseHex(const QString &text, quint32 *out)
{
    QString s = text.trimmed();
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        s = s.mid(2);
    bool ok = false;
    *out = s.toUInt(&ok, 16);
    return ok && *out <= 0x1FFFFFFF;
}

ProtocolConfigDialog::ProtocolConfigDialog(const ProtocolConfig &cfg, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("协议配置"));
    resize(860, 520);

    // 协议：列表完全来自已加载的插件，没装插件时只有“无”
    m_protocol = new QComboBox;
    m_protocol->addItem(QStringLiteral("无"), QString());
    for (const PluginManager::Entry &p : PluginManager::instance().entries())
        m_protocol->addItem(p.name, p.id);
    m_protocol->setCurrentIndex(qMax(0, m_protocol->findData(cfg.protocol)));

    m_pluginButton = new QPushButton(QStringLiteral("插件设置…"));
    m_pluginButton->setToolTip(QStringLiteral("打开该协议插件自己的配置页"));
    m_protocolHint = new QLabel;
    m_protocolHint->setObjectName(QStringLiteral("hintLabel"));
    m_protocolHint->setWordWrap(true);

    auto *protoBox = new QGroupBox(QStringLiteral("协议解析"));
    auto *protoForm = new QFormLayout(protoBox);
    auto *protoRow = new QHBoxLayout;
    protoRow->addWidget(m_protocol, 1);
    protoRow->addWidget(m_pluginButton);
    protoForm->addRow(QStringLiteral("协议:"), protoRow);
    protoForm->addRow(QString(), m_protocolHint);

    // 高亮规则
    m_rules = new QTableWidget(0, RcCount);
    m_rules->setHorizontalHeaderLabels({QStringLiteral("启用"), QStringLiteral("名称"), QStringLiteral("ID(hex)"),
                                        QStringLiteral("掩码(hex)"), QStringLiteral("帧类型"),
                                        QStringLiteral("数据匹配"), QStringLiteral("颜色")});
    m_rules->verticalHeader()->setVisible(false);
    m_rules->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rules->horizontalHeader()->setSectionResizeMode(RcData, QHeaderView::Stretch);
    m_rules->setColumnWidth(RcEnabled, 50);
    m_rules->setColumnWidth(RcName, 140);
    m_rules->setColumnWidth(RcId, 100);
    m_rules->setColumnWidth(RcMask, 100);
    m_rules->setColumnWidth(RcType, 90);
    m_rules->setColumnWidth(RcColor, 70);
    for (const HighlightRule &r : cfg.rules)
        addRuleRow(r);

    auto *addBtn = new QPushButton(QStringLiteral("添加"));
    auto *delBtn = new QPushButton(QStringLiteral("删除"));
    auto *upBtn = new QPushButton(QStringLiteral("上移"));
    auto *ruleHint = new QLabel(QStringLiteral(
        "按顺序匹配，第一条命中的规则决定行颜色。掩码为 0 表示任意 ID，7FF 表示精确匹配标准帧 ID。"
        "数据匹配如 <b>2B 40 60 ?\?</b>，每个半字节可用 ? 或 X 通配，留空表示不看数据。双击颜色格修改颜色。"));
    ruleHint->setObjectName(QStringLiteral("hintLabel"));
    ruleHint->setWordWrap(true);

    auto *ruleBtns = new QHBoxLayout;
    ruleBtns->addWidget(addBtn);
    ruleBtns->addWidget(delBtn);
    ruleBtns->addWidget(upBtn);
    ruleBtns->addStretch();

    auto *ruleBox = new QGroupBox(QStringLiteral("自定义高亮规则"));
    auto *ruleLayout = new QVBoxLayout(ruleBox);
    ruleLayout->addWidget(m_rules, 1);
    ruleLayout->addLayout(ruleBtns);
    ruleLayout->addWidget(ruleHint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(protoBox);
    layout->addWidget(ruleBox, 1);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &ProtocolConfigDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_protocol, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        updateProtocolHint();
        updatePluginButton();
    });
    connect(m_pluginButton, &QPushButton::clicked, this, &ProtocolConfigDialog::openPluginConfig);
    connect(addBtn, &QPushButton::clicked, this, [this] {
        HighlightRule r;
        r.name = QStringLiteral("规则 %1").arg(m_rules->rowCount() + 1);
        r.mask = 0x7FF;
        addRuleRow(r);
        m_rules->selectRow(m_rules->rowCount() - 1);
    });
    connect(delBtn, &QPushButton::clicked, this, [this] {
        const int row = m_rules->currentRow();
        if (row >= 0)
            m_rules->removeRow(row);
    });
    connect(upBtn, &QPushButton::clicked, this, [this] {
        const int row = m_rules->currentRow();
        if (row <= 0)
            return;
        // 交换相邻两行
        const ProtocolConfig cfg = config();
        QVector<HighlightRule> rules = cfg.rules;
        std::swap(rules[row], rules[row - 1]);
        m_rules->setRowCount(0);
        for (const HighlightRule &r : rules)
            addRuleRow(r);
        m_rules->selectRow(row - 1);
    });
    connect(m_rules, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (col != RcColor)
            return;
        QTableWidgetItem *item = m_rules->item(row, col);
        const QColor c = QColorDialog::getColor(item->background().color(), this, QStringLiteral("选择高亮颜色"));
        if (c.isValid()) {
            item->setBackground(c);
            item->setText(c.name());
        }
    });

    updateProtocolHint();
    updatePluginButton();
}

void ProtocolConfigDialog::addRuleRow(const HighlightRule &rule)
{
    const int row = m_rules->rowCount();
    m_rules->insertRow(row);

    auto *en = new QTableWidgetItem;
    en->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    en->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
    m_rules->setItem(row, RcEnabled, en);
    m_rules->setItem(row, RcName, new QTableWidgetItem(rule.name));
    m_rules->setItem(row, RcId, new QTableWidgetItem(hexText(rule.id)));
    m_rules->setItem(row, RcMask, new QTableWidgetItem(hexText(rule.mask)));
    m_rules->setItem(row, RcData, new QTableWidgetItem(rule.dataPattern));

    auto *type = new QComboBox;
    type->addItems({QStringLiteral("任意"), QStringLiteral("标准帧"), QStringLiteral("扩展帧")});
    type->setCurrentIndex(rule.frameType);
    m_rules->setCellWidget(row, RcType, type);

    auto *color = new QTableWidgetItem(rule.color.name());
    color->setBackground(rule.color);
    color->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    m_rules->setItem(row, RcColor, color);
}

void ProtocolConfigDialog::updateProtocolHint()
{
    const PluginManager::Entry *plugin =
        PluginManager::instance().find(m_protocol->currentData().toString());
    m_protocolHint->setText(plugin && !plugin->description.isEmpty()
                                ? plugin->description
                                : QStringLiteral("不解析协议，只按下方规则高亮。"));
}

void ProtocolConfigDialog::updatePluginButton()
{
    const PluginManager::Entry *plugin =
        PluginManager::instance().find(m_protocol->currentData().toString());
    m_pluginButton->setVisible(plugin && plugin->hasConfigPage && plugin->iface);
    m_pluginButton->setEnabled(plugin && plugin->hasConfigPage && plugin->iface);
}

void ProtocolConfigDialog::openPluginConfig()
{
    const PluginManager::Entry *plugin =
        PluginManager::instance().find(m_protocol->currentData().toString());
    if (!plugin || !plugin->iface)
        return;
    if (!PluginPage::show(this, plugin->id)) {
        QMessageBox::information(this, windowTitle(),
                                 QStringLiteral("插件“%1”没有可用的配置页。").arg(plugin->name));
    }
}

ProtocolConfig ProtocolConfigDialog::config() const
{
    ProtocolConfig cfg;
    cfg.protocol = m_protocol->currentData().toString();
    for (int row = 0; row < m_rules->rowCount(); ++row) {
        HighlightRule r;
        r.enabled = m_rules->item(row, RcEnabled)->checkState() == Qt::Checked;
        r.name = m_rules->item(row, RcName)->text().trimmed();
        parseHex(m_rules->item(row, RcId)->text(), &r.id);
        parseHex(m_rules->item(row, RcMask)->text(), &r.mask);
        r.frameType = qobject_cast<QComboBox *>(m_rules->cellWidget(row, RcType))->currentIndex();
        r.dataPattern = m_rules->item(row, RcData)->text().trimmed().toUpper();
        r.color = m_rules->item(row, RcColor)->background().color();
        r.compile();
        cfg.rules.append(r);
    }
    return cfg;
}

bool ProtocolConfigDialog::validate()
{
    for (int row = 0; row < m_rules->rowCount(); ++row) {
        quint32 v = 0;
        const QString name = m_rules->item(row, RcName)->text();
        if (!parseHex(m_rules->item(row, RcId)->text(), &v) || !parseHex(m_rules->item(row, RcMask)->text(), &v)) {
            QMessageBox::warning(this, windowTitle(), QStringLiteral("规则“%1”的 ID 或掩码不是有效的十六进制数").arg(name));
            return false;
        }
        HighlightRule r;
        r.dataPattern = m_rules->item(row, RcData)->text();
        if (!r.compile()) {
            QMessageBox::warning(this, windowTitle(), QStringLiteral("规则“%1”的数据匹配格式错误，示例：2B 40 60 ??").arg(name));
            return false;
        }
    }
    return true;
}

void ProtocolConfigDialog::accept()
{
    if (validate())
        QDialog::accept();
}
