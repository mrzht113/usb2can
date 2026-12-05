#include "periodicsendwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

enum Col { ColEnable, ColChannel, ColId, ColExt, ColType, ColData, ColPeriod, ColSent, ColCount };

PeriodicSendWidget::PeriodicSendWidget(QWidget *parent)
    : QWidget(parent)
{
    m_table = new QTableWidget(0, ColCount);
    m_table->setHorizontalHeaderLabels({QStringLiteral("启用"), QStringLiteral("通道"), QStringLiteral("帧ID(hex)"),
                                        QStringLiteral("扩展帧"), QStringLiteral("CAN类型"), QStringLiteral("数据(hex)"),
                                        QStringLiteral("周期"), QStringLiteral("已发送")});
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->horizontalHeader()->setSectionResizeMode(ColData, QHeaderView::Stretch);
    const int widths[] = {44, 180, 100, 56, 110, 0, 100, 150};
    for (int c = 0; c < ColCount; ++c)
        if (c != ColData)
            m_table->setColumnWidth(c, widths[c]);

    m_addBtn = new QPushButton(QStringLiteral("添加"));
    m_dupBtn = new QPushButton(QStringLiteral("复制"));
    m_delBtn = new QPushButton(QStringLiteral("删除"));
    m_startBtn = new QPushButton(QStringLiteral("开始定时发送"));
    m_startBtn->setObjectName(QStringLiteral("primaryButton"));
    m_stopBtn = new QPushButton(QStringLiteral("停止"));
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("hintLabel"));

    auto *bar = new QHBoxLayout;
    bar->addWidget(m_addBtn);
    bar->addWidget(m_dupBtn);
    bar->addWidget(m_delBtn);
    bar->addSpacing(16);
    bar->addWidget(m_startBtn);
    bar->addWidget(m_stopBtn);
    bar->addSpacing(8);
    bar->addWidget(m_status, 1);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    layout->addLayout(bar);
    layout->addWidget(m_table, 1);

    connect(m_addBtn, &QPushButton::clicked, this, [this] {
        addRow(true, m_targets.isEmpty() ? 0 : m_targets.first().channel, QStringLiteral("100"), false, 0,
               QStringLiteral("00 00 00 00 00 00 00 00"), 100);
        save();
    });
    connect(m_dupBtn, &QPushButton::clicked, this, &PeriodicSendWidget::duplicateSelected);
    connect(m_delBtn, &QPushButton::clicked, this, &PeriodicSendWidget::removeSelected);
    connect(m_startBtn, &QPushButton::clicked, this, &PeriodicSendWidget::start);
    connect(m_stopBtn, &QPushButton::clicked, this, &PeriodicSendWidget::stop);

    // 1 ms 精度的定时器：每次检查哪些行到期
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(1);
    connect(&m_timer, &QTimer::timeout, this, &PeriodicSendWidget::onTick);

    load();
    if (m_rows.isEmpty())   // 第一次打开给一行示例
        addRow(true, 0, QStringLiteral("100"), false, 0, QStringLiteral("00 11 22 33 44 55 66 77"), 100);
    updateUi();
}

PeriodicSendWidget::~PeriodicSendWidget()
{
    qDeleteAll(m_rows);
}

void PeriodicSendWidget::fillChannels(QComboBox *combo, int keep)
{
    const QSignalBlocker blocker(combo);
    combo->clear();
    for (const SendTarget &t : std::as_const(m_targets))
        combo->addItem(QStringLiteral("通道 %1").arg(t.channel), t.channel);
    int idx = combo->findData(keep);
    if (idx < 0) {   // 保存的通道现在不存在：仍然保留它，开始后这一行跳过
        combo->addItem(QStringLiteral("通道 %1（无）").arg(keep), keep);
        idx = combo->count() - 1;
    }
    combo->setCurrentIndex(idx);
}

void PeriodicSendWidget::setTargets(const QVector<SendTarget> &targets)
{
    m_targets = targets;
    for (Row *r : std::as_const(m_rows))
        fillChannels(r->channel, r->channel->currentData().toInt());
    updateCounters();
}

void PeriodicSendWidget::addRow(bool enabled, int channel, const QString &id, bool ext, int type, const QString &data, int periodMs)
{
    auto *r = new Row;
    const int row = m_table->rowCount();
    m_table->insertRow(row);

    r->enable = new QCheckBox;
    r->enable->setChecked(enabled);
    auto *center = new QWidget;   // 复选框在单元格里居中
    auto *cl = new QHBoxLayout(center);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setAlignment(Qt::AlignCenter);
    cl->addWidget(r->enable);
    m_table->setCellWidget(row, ColEnable, center);

    r->channel = new QComboBox;
    fillChannels(r->channel, channel);
    m_table->setCellWidget(row, ColChannel, r->channel);

    r->id = new QLineEdit(id);
    r->id->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("(0[xX])?[0-9A-Fa-f]{1,8}")), r->id));
    m_table->setCellWidget(row, ColId, r->id);

    r->ext = new QCheckBox;
    r->ext->setChecked(ext);
    auto *center2 = new QWidget;
    auto *cl2 = new QHBoxLayout(center2);
    cl2->setContentsMargins(0, 0, 0, 0);
    cl2->setAlignment(Qt::AlignCenter);
    cl2->addWidget(r->ext);
    m_table->setCellWidget(row, ColExt, center2);

    r->type = new QComboBox;
    r->type->addItems({QStringLiteral("CAN"), QStringLiteral("CANFD"), QStringLiteral("CANFD加速")});
    r->type->setCurrentIndex(qBound(0, type, 2));
    m_table->setCellWidget(row, ColType, r->type);

    r->data = new QLineEdit(data);
    r->data->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9A-Fa-f ]*")), r->data));
    m_table->setCellWidget(row, ColData, r->data);

    r->period = new QSpinBox;
    r->period->setRange(1, 3600000);
    r->period->setSuffix(QStringLiteral(" ms"));
    r->period->setValue(periodMs);
    m_table->setCellWidget(row, ColPeriod, r->period);

    m_table->setItem(row, ColSent, new QTableWidgetItem);
    m_rows.append(r);

    // 任何修改都重新解析这一行并保存；运行中修改立即生效
    auto changed = [this, r] {
        parseRow(*r);
        if (!m_loading)
            save();
    };
    connect(r->enable, &QCheckBox::toggled, this, changed);
    connect(r->channel, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
    connect(r->id, &QLineEdit::textChanged, this, changed);
    connect(r->ext, &QCheckBox::toggled, this, changed);
    connect(r->type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
    connect(r->data, &QLineEdit::textChanged, this, changed);
    connect(r->period, QOverload<int>::of(&QSpinBox::valueChanged), this, changed);
    parseRow(*r);
}

void PeriodicSendWidget::parseRow(Row &r)
{
    QString idText = r.id->text().trimmed();
    if (idText.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        idText = idText.mid(2);
    bool ok = false;
    const quint32 id = idText.toUInt(&ok, 16);
    CanFrame f;
    f.extended = r.ext->isChecked();
    f.fd = r.type->currentIndex() > 0;
    f.brs = r.type->currentIndex() == 2;
    QString dataText = r.data->text();
    dataText.remove(QLatin1Char(' '));
    f.data = QByteArray::fromHex(dataText.toLatin1());
    f.id = id;
    f.channel = r.channel->currentData().toInt();
    f.tx = true;

    QString error;
    if (!ok || id > (f.extended ? 0x1FFFFFFFu : 0x7FFu))
        error = QStringLiteral("帧ID超出范围");
    else if (dataText.size() % 2)
        error = QStringLiteral("数据的十六进制字符个数必须为偶数");
    else if (f.data.size() > (f.fd ? 64 : 8))
        error = QStringLiteral("数据超过 %1 字节").arg(f.fd ? 64 : 8);
    if (f.fd)
        f.data.append(QByteArray(CanUtil::roundUpFdLen(f.data.size()) - f.data.size(), '\0'));

    r.valid = error.isEmpty();
    r.frame = f;
    const QString bad = QStringLiteral("QLineEdit { background: #fde2e2; }");
    r.id->setStyleSheet(error.startsWith(QStringLiteral("帧ID")) ? bad : QString());
    r.data->setStyleSheet(r.valid || error.startsWith(QStringLiteral("帧ID")) ? QString() : bad);
    r.data->setToolTip(error);
    r.id->setToolTip(error);
}

void PeriodicSendWidget::duplicateSelected()
{
    const QModelIndexList sel = m_table->selectionModel()->selectedRows();
    if (sel.isEmpty())
        return;
    const Row *r = m_rows.at(sel.first().row());
    addRow(r->enable->isChecked(), r->channel->currentData().toInt(), r->id->text(), r->ext->isChecked(),
           r->type->currentIndex(), r->data->text(), r->period->value());
    save();
}

void PeriodicSendWidget::removeSelected()
{
    QList<int> rows;
    for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
        rows.append(i.row());
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int row : rows) {
        m_table->removeRow(row);
        delete m_rows.takeAt(row);
    }
    save();
    updateUi();
}

void PeriodicSendWidget::start()
{
    if (m_timer.isActive())
        return;
    int enabled = 0;
    for (Row *r : std::as_const(m_rows)) {
        r->next = 0;
        r->sent = r->failed = 0;
        enabled += r->enable->isChecked() && r->valid;
    }
    if (!enabled) {
        emit message(QStringLiteral("没有已启用且格式正确的行"));
        return;
    }
    m_clock.start();
    m_timer.start();
    updateUi();
    onTick();
}

void PeriodicSendWidget::stop()
{
    m_timer.stop();
    updateCounters();
    updateUi();
}

void PeriodicSendWidget::onTick()
{
    const qint64 now = m_clock.elapsed();
    QSet<int> ready;
    for (const SendTarget &t : std::as_const(m_targets))
        if (t.canSend)
            ready.insert(t.channel);

    for (Row *r : std::as_const(m_rows)) {
        if (!r->enable->isChecked() || !r->valid || now < r->next)
            continue;
        const int period = r->period->value();
        // 按固定节拍排下一次；落后超过一个周期时从现在重新对齐，不补发
        r->next = (r->next == 0 || now - r->next > period) ? now + period : r->next + period;
        if (!ready.contains(r->frame.channel))
            continue;   // 通道没启动：跳过，通道启动后自动开始
        bool accepted = false;
        emit frameReady(r->frame, &accepted);
        if (accepted)
            ++r->sent;
        else
            ++r->failed;
    }
    // 计数每 100 ms 刷新一次界面
    static qint64 lastUi = 0;
    if (now - lastUi >= 100 || now < lastUi) {
        lastUi = now;
        updateCounters();
    }
}

void PeriodicSendWidget::updateCounters()
{
    QSet<int> ready;
    for (const SendTarget &t : std::as_const(m_targets))
        if (t.canSend)
            ready.insert(t.channel);
    quint64 total = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row *r = m_rows[i];
        QString text = QString::number(r->sent);
        if (r->failed)
            text += QStringLiteral("  失败 %1").arg(r->failed);
        if (r->enable->isChecked() && !ready.contains(r->channel->currentData().toInt()))
            text += QStringLiteral("  通道未启动");
        m_table->item(i, ColSent)->setText(text);
        total += r->sent;
    }
    m_status->setText(m_timer.isActive() ? QStringLiteral("定时发送中，共 %1 帧").arg(total) : QString());
}

void PeriodicSendWidget::updateUi()
{
    const bool running = m_timer.isActive();
    m_startBtn->setEnabled(!running && !m_rows.isEmpty());
    m_stopBtn->setEnabled(running);
    m_delBtn->setEnabled(!m_rows.isEmpty());
    m_dupBtn->setEnabled(!m_rows.isEmpty());
}

void PeriodicSendWidget::save() const
{
    QJsonArray arr;
    for (const Row *r : m_rows) {
        QJsonObject o;
        o[QStringLiteral("enable")] = r->enable->isChecked();
        o[QStringLiteral("channel")] = r->channel->currentData().toInt();
        o[QStringLiteral("id")] = r->id->text();
        o[QStringLiteral("ext")] = r->ext->isChecked();
        o[QStringLiteral("type")] = r->type->currentIndex();
        o[QStringLiteral("data")] = r->data->text();
        o[QStringLiteral("period")] = r->period->value();
        arr.append(o);
    }
    QSettings().setValue(QStringLiteral("periodicSend/rows"), QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
}

void PeriodicSendWidget::load()
{
    m_loading = true;
    const QJsonArray arr = QJsonDocument::fromJson(QSettings().value(QStringLiteral("periodicSend/rows")).toString().toUtf8()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        addRow(o[QStringLiteral("enable")].toBool(true), o[QStringLiteral("channel")].toInt(), o[QStringLiteral("id")].toString(),
               o[QStringLiteral("ext")].toBool(), o[QStringLiteral("type")].toInt(), o[QStringLiteral("data")].toString(),
               o[QStringLiteral("period")].toInt(100));
    }
    m_loading = false;
}
