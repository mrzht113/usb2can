#include "ethercatconfigwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkInterface>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

enum SlaveColumn { ScPosition, ScName, ScVendor, ScProduct, ScAlias, ScState, ScCount };
enum PdoColumn { PdDir, PdIndex, PdSub, PdBits, PdName, PdCount };
enum SmColumn { SmName, SmStart, SmLength, SmDir, SmType, SmCount };

const QStringList kStates = {QStringLiteral("INIT"), QStringLiteral("PREOP"), QStringLiteral("SAFEOP"), QStringLiteral("OP")};

QSpinBox *spin(int min, int max, int value, const QString &suffix = QString())
{
    auto *s = new QSpinBox;
    s->setRange(min, max);
    s->setValue(value);
    s->setSuffix(suffix);
    return s;
}

QLineEdit *hexEdit()
{
    auto *e = new QLineEdit;
    e->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("(0[xX])?[0-9A-Fa-f]{1,8}")), e));
    e->setPlaceholderText(QStringLiteral("0x00000000"));
    return e;
}

QString hex(quint32 v, int width = 8)
{
    return QStringLiteral("0x") + QString::number(v, 16).rightJustified(width, QLatin1Char('0')).toUpper();
}

quint32 parseNum(const QString &text)
{
    bool ok = false;
    const QString t = text.trimmed();
    const quint32 v = t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive) ? t.mid(2).toUInt(&ok, 16) : t.toUInt(&ok, 16);
    return ok ? v : 0;
}

QLabel *hint(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("hintLabel"));
    l->setWordWrap(true);
    return l;
}

QTableWidget *table(const QStringList &headers)
{
    auto *t = new QTableWidget(0, headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    return t;
}

} // namespace

EtherCatConfigWidget::EtherCatConfigWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *tabs = new QTabWidget;
    tabs->addTab(buildMaster(), QStringLiteral("主站（PC 网卡）"));
    tabs->addTab(buildSlave(), QStringLiteral("从站（开发板 + ESC）"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    setConfig(BusConfig::defaults().ethercat);
}

QWidget *EtherCatConfigWidget::buildMaster()
{
    m_adapter = new QComboBox;
    auto *refresh = new QPushButton(QStringLiteral("刷新"));
    auto *adapterRow = new QHBoxLayout;
    adapterRow->addWidget(m_adapter, 1);
    adapterRow->addWidget(refresh);

    m_cycle = spin(62, 100000, 1000, QStringLiteral(" µs"));
    m_dc = new QCheckBox(QStringLiteral("启用分布式时钟 (DC)"));
    m_dcShift = spin(-50000, 50000, 0, QStringLiteral(" µs"));
    m_targetState = new QComboBox;
    m_targetState->addItems(kStates);
    m_stateTimeout = spin(100, 60000, 2000, QStringLiteral(" ms"));
    m_watchdog = spin(0, 10000, 100, QStringLiteral(" ms"));

    auto *net = new QGroupBox(QStringLiteral("网络"));
    auto *f = new QFormLayout(net);
    f->addRow(QStringLiteral("网卡:"), adapterRow);
    f->addRow(QStringLiteral("周期:"), m_cycle);
    f->addRow(QString(), m_dc);
    f->addRow(QStringLiteral("DC 同步偏移:"), m_dcShift);
    f->addRow(QStringLiteral("目标状态:"), m_targetState);
    f->addRow(QStringLiteral("状态切换超时:"), m_stateTimeout);
    f->addRow(QStringLiteral("过程数据看门狗:"), m_watchdog);

    m_slaves = table({QStringLiteral("位置"), QStringLiteral("名称"), QStringLiteral("Vendor ID"), QStringLiteral("Product Code"),
                      QStringLiteral("站别名"), QStringLiteral("期望状态")});
    m_slaves->horizontalHeader()->setSectionResizeMode(ScName, QHeaderView::Stretch);
    m_slaves->setColumnWidth(ScPosition, 50);
    m_slaves->setColumnWidth(ScVendor, 110);
    m_slaves->setColumnWidth(ScProduct, 110);
    auto *scan = new QPushButton(QStringLiteral("扫描从站"));
    scan->setEnabled(false);
    scan->setToolTip(QStringLiteral("需要 Npcap + EtherCAT 主站库（如 SOEM），尚未接入；现在可以手工录入期望的从站拓扑"));
    auto *add = new QPushButton(QStringLiteral("添加"));
    auto *del = new QPushButton(QStringLiteral("删除"));
    auto *btns = new QHBoxLayout;
    btns->addWidget(scan);
    btns->addStretch();
    btns->addWidget(add);
    btns->addWidget(del);

    auto *topo = new QGroupBox(QStringLiteral("从站拓扑（按连接顺序）"));
    auto *v = new QVBoxLayout(topo);
    v->addLayout(btns);
    v->addWidget(m_slaves, 1);
    v->addWidget(hint(QStringLiteral("启动时按位置核对 Vendor ID / Product Code，不一致的从站不会进入目标状态。")));

    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);
    layout->addWidget(net);
    layout->addWidget(topo, 1);

    connect(refresh, &QPushButton::clicked, this, &EtherCatConfigWidget::refreshAdapters);
    connect(m_dc, &QCheckBox::toggled, m_dcShift, &QWidget::setEnabled);
    connect(add, &QPushButton::clicked, this, [this] {
        EcSlave s;
        s.position = m_slaves->rowCount();
        s.name = QStringLiteral("从站 %1").arg(s.position);
        addSlaveRow(s);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        if (m_slaves->currentRow() >= 0)
            m_slaves->removeRow(m_slaves->currentRow());
    });
    refreshAdapters();
    return w;
}

QWidget *EtherCatConfigWidget::buildSlave()
{
    m_alias = spin(0, 65535, 0);
    m_vendor = hexEdit();
    m_product = hexEdit();
    m_revision = hexEdit();
    m_serial = hexEdit();
    m_deviceName = new QLineEdit;
    m_syncMode = new QComboBox;
    m_syncMode->addItem(QStringLiteral("自由运行 (FreeRun)"), QStringLiteral("FreeRun"));
    m_syncMode->addItem(QStringLiteral("SM 同步 (SM2 事件)"), QStringLiteral("SM"));
    m_syncMode->addItem(QStringLiteral("DC 同步 (SYNC0)"), QStringLiteral("DC"));
    m_sync0 = spin(62, 100000, 1000, QStringLiteral(" µs"));

    auto *id = new QGroupBox(QStringLiteral("设备身份（写入 ESC EEPROM / ESI）"));
    id->setMinimumWidth(360);
    auto *f = new QFormLayout(id);
    f->addRow(QStringLiteral("站别名:"), m_alias);
    f->addRow(QStringLiteral("Vendor ID:"), m_vendor);
    f->addRow(QStringLiteral("Product Code:"), m_product);
    f->addRow(QStringLiteral("Revision:"), m_revision);
    f->addRow(QStringLiteral("Serial:"), m_serial);
    f->addRow(QStringLiteral("设备名称:"), m_deviceName);
    f->addRow(QStringLiteral("同步模式:"), m_syncMode);
    f->addRow(QStringLiteral("SYNC0 周期:"), m_sync0);

    m_sm = table({QStringLiteral("SyncManager"), QStringLiteral("起始地址"), QStringLiteral("长度"), QStringLiteral("方向"), QStringLiteral("类型")});
    m_sm->setRowCount(4);
    const QStringList names = {QStringLiteral("SM0"), QStringLiteral("SM1"), QStringLiteral("SM2"), QStringLiteral("SM3")};
    const QStringList dirs = {QStringLiteral("主站→从站"), QStringLiteral("从站→主站"), QStringLiteral("主站→从站"), QStringLiteral("从站→主站")};
    const QStringList types = {QStringLiteral("邮箱输出"), QStringLiteral("邮箱输入"), QStringLiteral("过程数据输出"), QStringLiteral("过程数据输入")};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < SmCount; ++c) {
            auto *item = new QTableWidgetItem;
            if (c != SmStart && !(c == SmLength && r < 2))
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable); // 只读
            m_sm->setItem(r, c, item);
        }
        m_sm->item(r, SmName)->setText(names[r]);
        m_sm->item(r, SmDir)->setText(dirs[r]);
        m_sm->item(r, SmType)->setText(types[r]);
    }
    m_sm->horizontalHeader()->setSectionResizeMode(SmType, QHeaderView::Stretch);
    m_sm->setMaximumHeight(m_sm->verticalHeader()->defaultSectionSize() * 5 + 6);

    m_pdo = table({QStringLiteral("方向"), QStringLiteral("对象索引"), QStringLiteral("子索引"), QStringLiteral("位长"), QStringLiteral("名称")});
    m_pdo->horizontalHeader()->setSectionResizeMode(PdName, QHeaderView::Stretch);
    m_pdo->setColumnWidth(PdDir, 130);
    auto *add = new QPushButton(QStringLiteral("添加"));
    auto *del = new QPushButton(QStringLiteral("删除"));
    m_pdoSummary = hint(QString());
    auto *btns = new QHBoxLayout;
    btns->addWidget(m_pdoSummary, 1);
    btns->addWidget(add);
    btns->addWidget(del);

    auto *smBox = new QGroupBox(QStringLiteral("SyncManager（过程数据长度由 PDO 映射自动计算）"));
    auto *smv = new QVBoxLayout(smBox);
    smv->addWidget(m_sm);
    auto *pdoBox = new QGroupBox(QStringLiteral("PDO 映射（输出 = RxPDO 0x1600，输入 = TxPDO 0x1A00）"));
    auto *pv = new QVBoxLayout(pdoBox);
    pv->addWidget(m_pdo, 1);
    pv->addLayout(btns);

    auto *right = new QVBoxLayout;
    right->addWidget(smBox);
    right->addWidget(pdoBox, 1);

    auto *w = new QWidget;
    auto *layout = new QHBoxLayout(w);
    layout->addWidget(id);
    layout->addLayout(right, 1);

    connect(m_syncMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        m_sync0->setEnabled(m_syncMode->currentData().toString() == QLatin1String("DC"));
    });
    connect(add, &QPushButton::clicked, this, [this] {
        addPdoRow(EcPdoEntry{false, 0x6000, quint8(m_pdo->rowCount() + 1), 16, QStringLiteral("新条目")});
        updateSyncManagers();
    });
    connect(del, &QPushButton::clicked, this, [this] {
        if (m_pdo->currentRow() >= 0)
            m_pdo->removeRow(m_pdo->currentRow());
        updateSyncManagers();
    });
    connect(m_pdo, &QTableWidget::cellChanged, this, &EtherCatConfigWidget::updateSyncManagers);
    connect(m_sm, &QTableWidget::cellChanged, this, &EtherCatConfigWidget::updateSyncManagers);
    return w;
}

void EtherCatConfigWidget::refreshAdapters()
{
    const QString current = m_adapter->currentData().toString();
    m_adapter->clear();
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (i.type() != QNetworkInterface::Ethernet || i.hardwareAddress().isEmpty())
            continue;
        const bool up = i.flags().testFlag(QNetworkInterface::IsUp) && i.flags().testFlag(QNetworkInterface::IsRunning);
        m_adapter->addItem(QStringLiteral("%1  [%2]%3").arg(i.humanReadableName(), i.hardwareAddress(),
                                                           up ? QString() : QStringLiteral("  （未连接）")),
                           i.name());
    }
    if (m_adapter->count() == 0)
        m_adapter->addItem(QStringLiteral("（没有找到有线网卡）"), QString());
    const int idx = m_adapter->findData(current);
    if (idx >= 0)
        m_adapter->setCurrentIndex(idx);
}

void EtherCatConfigWidget::addSlaveRow(const EcSlave &s)
{
    const int row = m_slaves->rowCount();
    m_slaves->insertRow(row);
    m_slaves->setItem(row, ScPosition, new QTableWidgetItem(QString::number(s.position)));
    m_slaves->setItem(row, ScName, new QTableWidgetItem(s.name));
    m_slaves->setItem(row, ScVendor, new QTableWidgetItem(hex(s.vendorId)));
    m_slaves->setItem(row, ScProduct, new QTableWidgetItem(hex(s.productCode)));
    m_slaves->setItem(row, ScAlias, new QTableWidgetItem(QString::number(s.alias)));
    auto *state = new QComboBox;
    state->addItems(kStates);
    state->setCurrentText(s.state);
    m_slaves->setCellWidget(row, ScState, state);
}

void EtherCatConfigWidget::addPdoRow(const EcPdoEntry &p)
{
    const QSignalBlocker blocker(m_pdo);
    const int row = m_pdo->rowCount();
    m_pdo->insertRow(row);
    auto *dir = new QComboBox;
    dir->addItem(QStringLiteral("输出 (RxPDO)"), true);
    dir->addItem(QStringLiteral("输入 (TxPDO)"), false);
    dir->setCurrentIndex(p.output ? 0 : 1);
    m_pdo->setCellWidget(row, PdDir, dir);
    m_pdo->setItem(row, PdIndex, new QTableWidgetItem(hex(p.index, 4)));
    m_pdo->setItem(row, PdSub, new QTableWidgetItem(QString::number(p.subIndex)));
    m_pdo->setItem(row, PdBits, new QTableWidgetItem(QString::number(p.bits)));
    m_pdo->setItem(row, PdName, new QTableWidgetItem(p.name));
    connect(dir, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &EtherCatConfigWidget::updateSyncManagers);
}

void EtherCatConfigWidget::updateSyncManagers()
{
    const EtherCatConfig c = config();
    const QSignalBlocker blocker(m_sm);
    m_sm->item(2, SmLength)->setText(QString::number(c.outputBytes()));
    m_sm->item(3, SmLength)->setText(QString::number(c.inputBytes()));

    int outN = 0, inN = 0, outBits = 0, inBits = 0;
    for (const EcPdoEntry &p : c.pdo) {
        (p.output ? outN : inN)++;
        (p.output ? outBits : inBits) += p.bits;
    }
    m_pdoSummary->setText(QStringLiteral("输出 %1 项 %2 位 → %3 字节；输入 %4 项 %5 位 → %6 字节")
                              .arg(outN).arg(outBits).arg(c.outputBytes()).arg(inN).arg(inBits).arg(c.inputBytes()));
}

void EtherCatConfigWidget::setConfig(const EtherCatConfig &c)
{
    const int idx = m_adapter->findData(c.adapter);
    if (idx >= 0)
        m_adapter->setCurrentIndex(idx);
    m_cycle->setValue(c.cycleUs);
    m_dc->setChecked(c.dcEnabled);
    m_dcShift->setValue(c.dcShiftUs);
    m_dcShift->setEnabled(c.dcEnabled);
    m_targetState->setCurrentText(c.targetState);
    m_stateTimeout->setValue(c.stateTimeoutMs);
    m_watchdog->setValue(c.watchdogMs);
    m_slaves->setRowCount(0);
    for (const EcSlave &s : c.slaves)
        addSlaveRow(s);

    m_alias->setValue(c.stationAlias);
    m_vendor->setText(hex(c.vendorId));
    m_product->setText(hex(c.productCode));
    m_revision->setText(hex(c.revision));
    m_serial->setText(hex(c.serial));
    m_deviceName->setText(c.deviceName);
    const int sm = m_syncMode->findData(c.syncMode);
    m_syncMode->setCurrentIndex(qMax(0, sm));
    m_sync0->setValue(c.sync0CycleUs);
    m_sync0->setEnabled(c.syncMode == QLatin1String("DC"));

    {
        const QSignalBlocker blocker(m_sm);
        m_sm->item(0, SmStart)->setText(hex(quint32(c.mbxOutStart), 4));
        m_sm->item(0, SmLength)->setText(QString::number(c.mbxOutSize));
        m_sm->item(1, SmStart)->setText(hex(quint32(c.mbxInStart), 4));
        m_sm->item(1, SmLength)->setText(QString::number(c.mbxInSize));
        m_sm->item(2, SmStart)->setText(hex(quint32(c.outputsStart), 4));
        m_sm->item(3, SmStart)->setText(hex(quint32(c.inputsStart), 4));
    }
    m_pdo->setRowCount(0);
    for (const EcPdoEntry &p : c.pdo)
        addPdoRow(p);
    updateSyncManagers();
}

EtherCatConfig EtherCatConfigWidget::config() const
{
    EtherCatConfig c;
    c.adapter = m_adapter->currentData().toString();
    c.cycleUs = m_cycle->value();
    c.dcEnabled = m_dc->isChecked();
    c.dcShiftUs = m_dcShift->value();
    c.targetState = m_targetState->currentText();
    c.stateTimeoutMs = m_stateTimeout->value();
    c.watchdogMs = m_watchdog->value();
    for (int r = 0; r < m_slaves->rowCount(); ++r) {
        EcSlave s;
        s.position = m_slaves->item(r, ScPosition)->text().toInt();
        s.name = m_slaves->item(r, ScName)->text().trimmed();
        s.vendorId = parseNum(m_slaves->item(r, ScVendor)->text());
        s.productCode = parseNum(m_slaves->item(r, ScProduct)->text());
        s.alias = m_slaves->item(r, ScAlias)->text().toInt();
        s.state = qobject_cast<QComboBox *>(m_slaves->cellWidget(r, ScState))->currentText();
        c.slaves.append(s);
    }

    c.stationAlias = m_alias->value();
    c.vendorId = parseNum(m_vendor->text());
    c.productCode = parseNum(m_product->text());
    c.revision = parseNum(m_revision->text());
    c.serial = parseNum(m_serial->text());
    c.deviceName = m_deviceName->text().trimmed();
    c.syncMode = m_syncMode->currentData().toString();
    c.sync0CycleUs = m_sync0->value();
    c.mbxOutStart = int(parseNum(m_sm->item(0, SmStart)->text()));
    c.mbxOutSize = m_sm->item(0, SmLength)->text().toInt();
    c.mbxInStart = int(parseNum(m_sm->item(1, SmStart)->text()));
    c.mbxInSize = m_sm->item(1, SmLength)->text().toInt();
    c.outputsStart = int(parseNum(m_sm->item(2, SmStart)->text()));
    c.inputsStart = int(parseNum(m_sm->item(3, SmStart)->text()));
    for (int r = 0; r < m_pdo->rowCount(); ++r) {
        EcPdoEntry p;
        p.output = qobject_cast<QComboBox *>(m_pdo->cellWidget(r, PdDir))->currentData().toBool();
        p.index = quint16(parseNum(m_pdo->item(r, PdIndex)->text()));
        p.subIndex = quint8(m_pdo->item(r, PdSub)->text().toUInt());
        p.bits = m_pdo->item(r, PdBits)->text().toInt();
        p.name = m_pdo->item(r, PdName)->text().trimmed();
        c.pdo.append(p);
    }
    return c;
}
