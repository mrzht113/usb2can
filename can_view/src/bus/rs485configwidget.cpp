#include "rs485configwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

enum PollColumn { PcEnabled, PcName, PcSlave, PcFunction, PcAddress, PcCount, PcType, PcOrder, PcPeriod, PcCount_ };

QSpinBox *spin(int min, int max, int value, const QString &suffix = QString())
{
    auto *s = new QSpinBox;
    s->setRange(min, max);
    s->setValue(value);
    s->setSuffix(suffix);
    return s;
}

QComboBox *combo(const QList<QPair<QString, QVariant>> &items)
{
    auto *c = new QComboBox;
    for (const auto &i : items)
        c->addItem(i.first, i.second);
    return c;
}

void select(QComboBox *c, const QVariant &v)
{
    const int i = c->findData(v);
    if (i >= 0)
        c->setCurrentIndex(i);
}

QLabel *hint(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("hintLabel"));
    l->setWordWrap(true);
    return l;
}

QLabel *monoLabel()
{
    auto *l = new QLabel;
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont f(QStringLiteral("Consolas"));
    f.setStyleHint(QFont::Monospace);
    l->setFont(f);
    l->setWordWrap(true);
    return l;
}

} // namespace

Rs485ConfigWidget::Rs485ConfigWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pages = new QStackedWidget;
    m_pages->addWidget(buildRaw());
    m_pages->addWidget(buildModbus());
    m_pages->addWidget(buildCustom());

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(buildPhysical());
    layout->addWidget(m_pages, 1);

    connect(m_mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &Rs485ConfigWidget::updateModeUi);
    setConfig(BusConfig::defaults().rs485);
}

QWidget *Rs485ConfigWidget::buildPhysical()
{
    m_channel = spin(0, 7, 0);
    m_baud = new QComboBox;
    m_baud->setEditable(true);
    for (int b : {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600, 1000000, 2000000})
        m_baud->addItem(QString::number(b));
    m_baud->setValidator(new QIntValidator(300, 10000000, m_baud));
    m_dataBits = combo({{QStringLiteral("8"), 8}, {QStringLiteral("7"), 7}});
    m_parity = combo({{QStringLiteral("无 (N)"), QStringLiteral("N")}, {QStringLiteral("奇 (O)"), QStringLiteral("O")},
                      {QStringLiteral("偶 (E)"), QStringLiteral("E")}});
    m_stopBits = combo({{QStringLiteral("1"), 1}, {QStringLiteral("2"), 2}});
    m_termination = new QCheckBox(QStringLiteral("启用 120Ω 终端电阻"));
    m_deLead = spin(0, 10000, 0, QStringLiteral(" µs"));
    m_deLag = spin(0, 10000, 0, QStringLiteral(" µs"));
    m_mode = combo({{QStringLiteral("原始收发 / 监视"), QStringLiteral("raw")}, {QStringLiteral("Modbus RTU"), QStringLiteral("modbus")},
                    {QStringLiteral("私有协议"), QStringLiteral("custom")}});

    auto *box = new QGroupBox(QStringLiteral("物理层"));
    auto *g = new QGridLayout(box);
    int row = 0;
    auto add = [&](int col, const QString &label, QWidget *w) {
        g->addWidget(new QLabel(label), row, col * 2, Qt::AlignRight);
        g->addWidget(w, row, col * 2 + 1);
    };
    add(0, QStringLiteral("通道:"), m_channel);
    add(1, QStringLiteral("波特率:"), m_baud);
    add(2, QStringLiteral("数据位:"), m_dataBits);
    ++row;
    add(0, QStringLiteral("校验:"), m_parity);
    add(1, QStringLiteral("停止位:"), m_stopBits);
    add(2, QStringLiteral("工作模式:"), m_mode);
    ++row;
    add(0, QStringLiteral("DE 提前:"), m_deLead);
    add(1, QStringLiteral("DE 延后:"), m_deLag);
    g->addWidget(m_termination, row, 4, 1, 2);
    ++row;
    g->addWidget(hint(QStringLiteral("半双工。DE 提前/延后是发送前后收发器方向切换的保护时间，收发器切换慢或总线较长时适当加大。")), row, 0, 1, 6);
    return box;
}

QWidget *Rs485ConfigWidget::buildRaw()
{
    m_display = combo({{QStringLiteral("HEX"), QStringLiteral("hex")}, {QStringLiteral("ASCII"), QStringLiteral("ascii")}});
    m_split = combo({{QStringLiteral("按空闲超时"), QStringLiteral("timeout")}, {QStringLiteral("按固定长度"), QStringLiteral("length")},
                     {QStringLiteral("按结束符"), QStringLiteral("delimiter")}});
    m_splitTimeout = spin(1, 10000, 20, QStringLiteral(" ms"));
    m_splitLength = spin(1, 4096, 8, QStringLiteral(" 字节"));
    m_delimiter = new QLineEdit;
    m_delimiter->setPlaceholderText(QStringLiteral("如 0D 0A"));

    auto *box = new QGroupBox(QStringLiteral("原始收发 / 监视"));
    auto *f = new QFormLayout(box);
    f->addRow(QStringLiteral("显示格式:"), m_display);
    f->addRow(QStringLiteral("分帧方式:"), m_split);
    f->addRow(QStringLiteral("空闲超时:"), m_splitTimeout);
    f->addRow(QStringLiteral("固定长度:"), m_splitLength);
    f->addRow(QStringLiteral("结束符 (hex):"), m_delimiter);
    f->addRow(hint(QStringLiteral("收到的字节按分帧方式切成一条条报文显示；总线监视时只收不发。")));

    auto updateSplit = [this] {
        const QString s = m_split->currentData().toString();
        m_splitTimeout->setEnabled(s == QLatin1String("timeout"));
        m_splitLength->setEnabled(s == QLatin1String("length"));
        m_delimiter->setEnabled(s == QLatin1String("delimiter"));
    };
    connect(m_split, QOverload<int>::of(&QComboBox::currentIndexChanged), this, updateSplit);
    updateSplit();
    return box;
}

QWidget *Rs485ConfigWidget::buildModbus()
{
    m_modbusRole = combo({{QStringLiteral("主站（轮询从站）"), QStringLiteral("master")}, {QStringLiteral("从站（应答主站）"), QStringLiteral("slave")}});
    m_localAddress = spin(1, 247, 1);
    m_responseTimeout = spin(10, 10000, 200, QStringLiteral(" ms"));
    m_retries = spin(0, 10, 2);
    m_frameGap = spin(0, 1000, 10, QStringLiteral(" ms"));

    m_polls = new QTableWidget(0, PcCount_);
    m_polls->setHorizontalHeaderLabels({QStringLiteral("启用"), QStringLiteral("名称"), QStringLiteral("从站"), QStringLiteral("功能码"),
                                        QStringLiteral("起始地址"), QStringLiteral("数量"), QStringLiteral("数据类型"),
                                        QStringLiteral("字节序"), QStringLiteral("周期(ms)")});
    m_polls->verticalHeader()->setVisible(false);
    m_polls->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_polls->horizontalHeader()->setSectionResizeMode(PcName, QHeaderView::Stretch);
    m_polls->setColumnWidth(PcEnabled, 44);
    m_polls->setColumnWidth(PcFunction, 150);
    m_polls->setColumnWidth(PcType, 90);
    m_polls->setColumnWidth(PcOrder, 70);

    auto *addBtn = new QPushButton(QStringLiteral("添加"));
    auto *delBtn = new QPushButton(QStringLiteral("删除"));
    m_modbusPreview = monoLabel();

    auto *top = new QHBoxLayout;
    auto *f1 = new QFormLayout;
    f1->addRow(QStringLiteral("角色:"), m_modbusRole);
    f1->addRow(QStringLiteral("本机地址:"), m_localAddress);
    auto *f2 = new QFormLayout;
    f2->addRow(QStringLiteral("响应超时:"), m_responseTimeout);
    f2->addRow(QStringLiteral("重试次数:"), m_retries);
    auto *f3 = new QFormLayout;
    f3->addRow(QStringLiteral("帧间隔:"), m_frameGap);
    top->addLayout(f1);
    top->addLayout(f2);
    top->addLayout(f3);
    top->addStretch();

    auto *btns = new QHBoxLayout;
    btns->addWidget(new QLabel(QStringLiteral("轮询任务（主站）:")));
    btns->addStretch();
    btns->addWidget(addBtn);
    btns->addWidget(delBtn);

    auto *box = new QGroupBox(QStringLiteral("Modbus RTU"));
    auto *v = new QVBoxLayout(box);
    v->addLayout(top);
    v->addLayout(btns);
    v->addWidget(m_polls, 1);
    v->addWidget(new QLabel(QStringLiteral("选中行的请求帧:")));
    v->addWidget(m_modbusPreview);

    connect(addBtn, &QPushButton::clicked, this, [this] {
        ModbusPoll p;
        p.name = QStringLiteral("任务 %1").arg(m_polls->rowCount() + 1);
        addPollRow(p);
        m_polls->selectRow(m_polls->rowCount() - 1);
    });
    connect(delBtn, &QPushButton::clicked, this, [this] {
        if (m_polls->currentRow() >= 0)
            m_polls->removeRow(m_polls->currentRow());
        updateModbusPreview();
    });
    connect(m_polls, &QTableWidget::currentCellChanged, this, &Rs485ConfigWidget::updateModbusPreview);
    connect(m_polls, &QTableWidget::cellChanged, this, &Rs485ConfigWidget::updateModbusPreview);
    connect(m_modbusRole, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        const bool master = m_modbusRole->currentData().toString() == QLatin1String("master");
        m_localAddress->setEnabled(!master);
        m_polls->setEnabled(master);
    });
    return box;
}

QWidget *Rs485ConfigWidget::buildCustom()
{
    m_header = new QLineEdit;
    m_header->setPlaceholderText(QStringLiteral("如 AA 55，可留空"));
    m_trailer = new QLineEdit;
    m_trailer->setPlaceholderText(QStringLiteral("如 0D 0A，可留空"));
    m_hasLength = new QCheckBox(QStringLiteral("帧头后有长度字段"));
    m_lengthSize = combo({{QStringLiteral("1 字节"), 1}, {QStringLiteral("2 字节"), 2}});
    m_lengthEndian = combo({{QStringLiteral("大端"), true}, {QStringLiteral("小端"), false}});
    m_lengthCovers = combo({{QStringLiteral("仅数据"), QStringLiteral("data")}, {QStringLiteral("整帧"), QStringLiteral("all")}});
    m_lengthAdjust = spin(-255, 255, 0);
    m_checksum = combo({{QStringLiteral("无"), QStringLiteral("none")}, {QStringLiteral("累加和 (8 位)"), QStringLiteral("sum8")},
                        {QStringLiteral("异或 (8 位)"), QStringLiteral("xor8")}, {QStringLiteral("CRC16-Modbus"), QStringLiteral("crc16modbus")},
                        {QStringLiteral("CRC16-CCITT"), QStringLiteral("crc16ccitt")}, {QStringLiteral("CRC32"), QStringLiteral("crc32")}});
    m_checkRange = combo({{QStringLiteral("帧头之后"), QStringLiteral("afterHeader")}, {QStringLiteral("整帧（含帧头）"), QStringLiteral("all")}});
    m_checkEndian = combo({{QStringLiteral("小端"), false}, {QStringLiteral("大端"), true}});
    m_maxFrame = spin(4, 4096, 256, QStringLiteral(" 字节"));
    m_samplePayload = new QLineEdit(QStringLiteral("01 02 03"));
    m_customFrame = monoLabel();
    m_parseInput = new QLineEdit;
    m_parseInput->setPlaceholderText(QStringLiteral("粘贴一段收到的十六进制报文，测试能否按当前格式解析"));
    m_parseResult = new QPlainTextEdit;
    m_parseResult->setReadOnly(true);
    m_customFrame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    auto *fmt = new QGroupBox(QStringLiteral("帧格式：帧头 | 长度 | 数据 | 校验 | 帧尾"));
    auto *g = new QGridLayout(fmt);
    int row = 0;
    auto add = [&](int col, const QString &label, QWidget *w) {
        g->addWidget(new QLabel(label), row, col * 2, Qt::AlignRight);
        g->addWidget(w, row, col * 2 + 1);
    };
    add(0, QStringLiteral("帧头:"), m_header);
    add(1, QStringLiteral("帧尾:"), m_trailer);
    add(2, QStringLiteral("最大帧长:"), m_maxFrame);
    ++row;
    g->addWidget(m_hasLength, row, 1);
    add(1, QStringLiteral("长度字段:"), m_lengthSize);
    add(2, QStringLiteral("字节序:"), m_lengthEndian);
    ++row;
    add(0, QStringLiteral("长度含义:"), m_lengthCovers);
    add(1, QStringLiteral("长度修正:"), m_lengthAdjust);
    ++row;
    add(0, QStringLiteral("校验:"), m_checksum);
    add(1, QStringLiteral("校验范围:"), m_checkRange);
    add(2, QStringLiteral("校验字节序:"), m_checkEndian);

    auto *test = new QGroupBox(QStringLiteral("预览与测试"));
    auto *f = new QFormLayout(test);
    f->addRow(QStringLiteral("示例数据:"), m_samplePayload);
    f->addRow(QStringLiteral("生成的帧:"), m_customFrame);
    f->addRow(QStringLiteral("解析测试:"), m_parseInput);
    f->addRow(QString(), m_parseResult);

    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(fmt);
    v->addWidget(test, 1);

    for (QLineEdit *e : {m_header, m_trailer, m_samplePayload, m_parseInput})
        connect(e, &QLineEdit::textChanged, this, &Rs485ConfigWidget::updateCustomPreview);
    for (QComboBox *c : {m_lengthSize, m_lengthEndian, m_lengthCovers, m_checksum, m_checkRange, m_checkEndian})
        connect(c, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &Rs485ConfigWidget::updateCustomPreview);
    connect(m_lengthAdjust, QOverload<int>::of(&QSpinBox::valueChanged), this, &Rs485ConfigWidget::updateCustomPreview);
    connect(m_maxFrame, QOverload<int>::of(&QSpinBox::valueChanged), this, &Rs485ConfigWidget::updateCustomPreview);
    connect(m_hasLength, &QCheckBox::toggled, this, [this](bool on) {
        m_lengthSize->setEnabled(on);
        m_lengthEndian->setEnabled(on);
        m_lengthCovers->setEnabled(on);
        m_lengthAdjust->setEnabled(on);
        updateCustomPreview();
    });
    return w;
}

void Rs485ConfigWidget::addPollRow(const ModbusPoll &p)
{
    const QSignalBlocker blocker(m_polls);
    const int row = m_polls->rowCount();
    m_polls->insertRow(row);

    auto *en = new QTableWidgetItem;
    en->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    en->setCheckState(p.enabled ? Qt::Checked : Qt::Unchecked);
    m_polls->setItem(row, PcEnabled, en);
    m_polls->setItem(row, PcName, new QTableWidgetItem(p.name));
    m_polls->setItem(row, PcSlave, new QTableWidgetItem(QString::number(p.slave)));
    m_polls->setItem(row, PcAddress, new QTableWidgetItem(QString::number(p.address)));
    m_polls->setItem(row, PcCount, new QTableWidgetItem(QString::number(p.count)));
    m_polls->setItem(row, PcPeriod, new QTableWidgetItem(QString::number(p.periodMs)));

    auto *fc = new QComboBox;
    for (int f : {1, 2, 3, 4, 5, 6, 15, 16})
        fc->addItem(BusUtil::modbusFunctionName(f), f);
    select(fc, p.function);
    m_polls->setCellWidget(row, PcFunction, fc);
    auto *type = new QComboBox;
    type->addItems({QStringLiteral("UINT16"), QStringLiteral("INT16"), QStringLiteral("UINT32"), QStringLiteral("INT32"),
                    QStringLiteral("FLOAT32"), QStringLiteral("BOOL")});
    type->setCurrentText(p.type);
    m_polls->setCellWidget(row, PcType, type);
    auto *order = new QComboBox;
    order->addItems({QStringLiteral("ABCD"), QStringLiteral("CDAB"), QStringLiteral("BADC"), QStringLiteral("DCBA")});
    order->setCurrentText(p.order);
    m_polls->setCellWidget(row, PcOrder, order);
    connect(fc, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &Rs485ConfigWidget::updateModbusPreview);
}

ModbusPoll Rs485ConfigWidget::pollAt(int row) const
{
    ModbusPoll p;
    p.enabled = m_polls->item(row, PcEnabled)->checkState() == Qt::Checked;
    p.name = m_polls->item(row, PcName)->text().trimmed();
    p.slave = m_polls->item(row, PcSlave)->text().toInt();
    p.function = qobject_cast<QComboBox *>(m_polls->cellWidget(row, PcFunction))->currentData().toInt();
    p.address = m_polls->item(row, PcAddress)->text().toInt();
    p.count = m_polls->item(row, PcCount)->text().toInt();
    p.type = qobject_cast<QComboBox *>(m_polls->cellWidget(row, PcType))->currentText();
    p.order = qobject_cast<QComboBox *>(m_polls->cellWidget(row, PcOrder))->currentText();
    p.periodMs = m_polls->item(row, PcPeriod)->text().toInt();
    return p;
}

void Rs485ConfigWidget::updateModbusPreview()
{
    const int row = m_polls->currentRow() >= 0 ? m_polls->currentRow() : (m_polls->rowCount() > 0 ? 0 : -1);
    if (row < 0) {
        m_modbusPreview->setText(QStringLiteral("（没有轮询任务）"));
        return;
    }
    const ModbusPoll p = pollAt(row);
    const QByteArray f = BusUtil::modbusRequest(p);
    m_modbusPreview->setText(QStringLiteral("%1　　（从站 %2，%3，地址 %4，数量 %5，末两字节为 CRC）")
                                 .arg(BusUtil::toHex(f)).arg(p.slave).arg(BusUtil::modbusFunctionName(p.function))
                                 .arg(p.address).arg(p.count));
}

void Rs485ConfigWidget::updateCustomPreview()
{
    const Rs485Config c = config();
    QByteArray payload;
    QByteArray frame;
    QString error;
    if (!BusUtil::parseHex(m_samplePayload->text(), &payload))
        m_customFrame->setText(QStringLiteral("示例数据不是有效的十六进制"));
    else if (!BusUtil::buildCustomFrame(c, payload, &frame, &error))
        m_customFrame->setText(error);
    else
        m_customFrame->setText(QStringLiteral("%1　　（%2 字节）").arg(BusUtil::toHex(frame)).arg(frame.size()));

    QByteArray input;
    if (m_parseInput->text().trimmed().isEmpty())
        m_parseResult->setPlainText(QStringLiteral("可以把上面“生成的帧”复制到这里试试。"));
    else if (!BusUtil::parseHex(m_parseInput->text(), &input))
        m_parseResult->setPlainText(QStringLiteral("输入不是有效的十六进制"));
    else
        m_parseResult->setPlainText(BusUtil::parseCustomFrame(c, input));
}

void Rs485ConfigWidget::updateModeUi()
{
    m_pages->setCurrentIndex(qMax(0, m_mode->currentIndex()));
}

void Rs485ConfigWidget::setConfig(const Rs485Config &c)
{
    m_channel->setValue(c.channel);
    m_baud->setCurrentText(QString::number(c.baud));
    select(m_dataBits, c.dataBits);
    select(m_parity, c.parity);
    select(m_stopBits, c.stopBits);
    m_termination->setChecked(c.termination);
    m_deLead->setValue(c.deLeadUs);
    m_deLag->setValue(c.deLagUs);
    select(m_mode, c.mode);

    select(m_display, c.display);
    select(m_split, c.split);
    m_splitTimeout->setValue(c.splitTimeoutMs);
    m_splitLength->setValue(c.splitLength);
    m_delimiter->setText(c.delimiter);

    select(m_modbusRole, c.modbusRole);
    m_localAddress->setValue(c.localAddress);
    m_responseTimeout->setValue(c.responseTimeoutMs);
    m_retries->setValue(c.retries);
    m_frameGap->setValue(c.frameGapMs);
    m_polls->setRowCount(0);
    for (const ModbusPoll &p : c.polls)
        addPollRow(p);
    const bool master = c.modbusRole == QLatin1String("master");
    m_localAddress->setEnabled(!master);
    m_polls->setEnabled(master);

    m_header->setText(c.header);
    m_trailer->setText(c.trailer);
    m_hasLength->setChecked(c.hasLength);
    select(m_lengthSize, c.lengthSize);
    select(m_lengthEndian, c.lengthBigEndian);
    select(m_lengthCovers, c.lengthCovers);
    m_lengthAdjust->setValue(c.lengthAdjust);
    select(m_checksum, c.checksum);
    select(m_checkRange, c.checkRange);
    select(m_checkEndian, c.checkBigEndian);
    m_maxFrame->setValue(c.maxFrame);
    for (QWidget *w : QList<QWidget *>{m_lengthSize, m_lengthEndian, m_lengthCovers, m_lengthAdjust})
        w->setEnabled(c.hasLength);

    updateModeUi();
    updateModbusPreview();
    updateCustomPreview();
}

Rs485Config Rs485ConfigWidget::config() const
{
    Rs485Config c;
    c.channel = m_channel->value();
    c.baud = m_baud->currentText().toInt();
    c.dataBits = m_dataBits->currentData().toInt();
    c.parity = m_parity->currentData().toString();
    c.stopBits = m_stopBits->currentData().toInt();
    c.termination = m_termination->isChecked();
    c.deLeadUs = m_deLead->value();
    c.deLagUs = m_deLag->value();
    c.mode = m_mode->currentData().toString();

    c.display = m_display->currentData().toString();
    c.split = m_split->currentData().toString();
    c.splitTimeoutMs = m_splitTimeout->value();
    c.splitLength = m_splitLength->value();
    c.delimiter = m_delimiter->text().trimmed().toUpper();

    c.modbusRole = m_modbusRole->currentData().toString();
    c.localAddress = m_localAddress->value();
    c.responseTimeoutMs = m_responseTimeout->value();
    c.retries = m_retries->value();
    c.frameGapMs = m_frameGap->value();
    for (int row = 0; row < m_polls->rowCount(); ++row)
        c.polls.append(pollAt(row));

    c.header = m_header->text().trimmed().toUpper();
    c.trailer = m_trailer->text().trimmed().toUpper();
    c.hasLength = m_hasLength->isChecked();
    c.lengthSize = m_lengthSize->currentData().toInt();
    c.lengthBigEndian = m_lengthEndian->currentData().toBool();
    c.lengthCovers = m_lengthCovers->currentData().toString();
    c.lengthAdjust = m_lengthAdjust->value();
    c.checksum = m_checksum->currentData().toString();
    c.checkRange = m_checkRange->currentData().toString();
    c.checkBigEndian = m_checkEndian->currentData().toBool();
    c.maxFrame = m_maxFrame->value();
    return c;
}
