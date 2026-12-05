#include "sendwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QStandardItemModel>

SendWidget::SendWidget(QWidget *parent)
    : QWidget(parent)
{
    m_channel = new ChannelSelector;

    m_frameType = new QComboBox;
    m_frameType->addItems({QStringLiteral("标准帧"), QStringLiteral("扩展帧")});

    m_frameFormat = new QComboBox;
    m_frameFormat->addItems({QStringLiteral("数据帧"), QStringLiteral("远程帧")});

    m_canType = new QComboBox;
    m_canType->addItems({QStringLiteral("CAN"), QStringLiteral("CANFD"), QStringLiteral("CANFD加速")});

    m_id = new QLineEdit(QStringLiteral("123"));
    m_id->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("(0[xX])?[0-9A-Fa-f]{1,8}")), m_id));
    m_id->setMaximumWidth(110);

    m_data = new QLineEdit(QStringLiteral("00 11 22 33 44 55 66 77"));
    m_data->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9A-Fa-f ]*")), m_data));
    m_data->setMinimumWidth(320);

    m_lenLabel = new QLabel;
    m_lenLabel->setMinimumWidth(60);

    m_count = new QSpinBox;
    m_count->setRange(1, 10000000);
    m_count->setValue(1);

    m_interval = new QSpinBox;
    m_interval->setRange(0, 100000);
    m_interval->setValue(10);
    m_interval->setSuffix(QStringLiteral(" ms"));

    m_idInc = new QCheckBox(QStringLiteral("ID递增"));
    m_dataInc = new QCheckBox(QStringLiteral("数据递增"));

    m_sendBtn = new QPushButton(QStringLiteral("发送"));
    m_sendBtn->setObjectName(QStringLiteral("primaryButton"));
    m_stopBtn = new QPushButton(QStringLiteral("停止"));
    m_progress = new QLabel;
    m_progress->setObjectName(QStringLiteral("hintLabel"));

    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(8, 8, 8, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);

    int col = 0;
    auto addPair = [&](int row, const QString &label, QWidget *w, int span = 1) {
        grid->addWidget(new QLabel(label), row, col++, Qt::AlignRight);
        grid->addWidget(w, row, col, 1, span);
        col += span;
    };

    addPair(0, QStringLiteral("通道:"), m_channel);
    addPair(0, QStringLiteral("帧类型:"), m_frameType);
    addPair(0, QStringLiteral("帧格式:"), m_frameFormat);
    addPair(0, QStringLiteral("CAN类型:"), m_canType);
    addPair(0, QStringLiteral("帧ID(hex):"), m_id);
    grid->addWidget(m_idInc, 0, col++);
    grid->setColumnStretch(col, 1);

    col = 0;
    addPair(1, QStringLiteral("数据(hex):"), m_data, 5);
    grid->addWidget(m_lenLabel, 1, col++);
    grid->addWidget(m_dataInc, 1, col++);

    col = 0;
    addPair(2, QStringLiteral("发送次数:"), m_count);
    addPair(2, QStringLiteral("发送间隔:"), m_interval);
    auto *btnRow = new QHBoxLayout;
    btnRow->addWidget(m_sendBtn);
    btnRow->addWidget(m_stopBtn);
    btnRow->addWidget(m_progress);
    btnRow->addStretch();
    grid->addLayout(btnRow, 2, col, 1, 5);

    connect(m_sendBtn, &QPushButton::clicked, this, &SendWidget::startSending);
    connect(m_stopBtn, &QPushButton::clicked, this, &SendWidget::stopSending);
    connect(m_data, &QLineEdit::returnPressed, this, &SendWidget::startSending);
    connect(m_data, &QLineEdit::textChanged, this, &SendWidget::updateLengthLabel);
    connect(m_canType, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        const bool fd = m_canType->currentIndex() > 0;
        if (fd)
            m_frameFormat->setCurrentIndex(0); // CANFD 没有远程帧
        m_frameFormat->setEnabled(!fd);
        updateLengthLabel();
    });
    connect(&m_timer, &QTimer::timeout, this, &SendWidget::onTick);
    connect(m_channel, &ChannelSelector::targetChanged, this, &SendWidget::onTargetChanged);

    updateLengthLabel();
    updateUi();
}

void SendWidget::setTargets(const QVector<SendTarget> &targets)
{
    m_channel->setTargets(targets);
    onTargetChanged();
}

void SendWidget::onTargetChanged()
{
    const SendTarget t = m_channel->current();
    m_ready = t.canSend;
    m_fdEnabled = t.fd;
    if (!m_fdEnabled && m_canType->currentIndex() > 0)
        m_canType->setCurrentIndex(0);
    if (!m_ready || (isSending() && t.channel != m_current.channel))
        stopSending();
    updateUi();
}

void SendWidget::updateUi()
{
    const bool sending = m_timer.isActive();
    m_sendBtn->setEnabled(m_ready && !sending);
    m_stopBtn->setEnabled(sending);
    m_channel->setEnabled(!sending);
    for (int i = 1; i < m_canType->count(); ++i) {
        // 禁用 CANFD 选项
        auto *model = qobject_cast<QStandardItemModel *>(m_canType->model());
        if (model)
            model->item(i)->setEnabled(m_fdEnabled);
    }
}

void SendWidget::updateLengthLabel()
{
    const QByteArray bytes = QByteArray::fromHex(m_data->text().toLatin1());
    const bool fd = m_canType->currentIndex() > 0;
    const int max = fd ? 64 : 8;
    if (bytes.size() > max)
        m_lenLabel->setText(QStringLiteral("<font color=#d03030>长度 %1 &gt; %2</font>").arg(bytes.size()).arg(max));
    else if (fd && CanUtil::roundUpFdLen(bytes.size()) != bytes.size())
        m_lenLabel->setText(QStringLiteral("长度: %1→%2").arg(bytes.size()).arg(CanUtil::roundUpFdLen(bytes.size())));
    else
        m_lenLabel->setText(QStringLiteral("长度: %1").arg(bytes.size()));
}

bool SendWidget::buildFrame(CanFrame &f, QString *error) const
{
    QString idText = m_id->text().trimmed();
    if (idText.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        idText = idText.mid(2);
    bool ok = false;
    const quint32 id = idText.toUInt(&ok, 16);
    f.extended = m_frameType->currentIndex() == 1;
    const quint32 maxId = f.extended ? 0x1FFFFFFF : 0x7FF;
    if (!ok || id > maxId) {
        *error = QStringLiteral("帧ID无效，%1范围 0~0x%2").arg(m_frameType->currentText()).arg(maxId, 0, 16);
        return false;
    }
    f.id = id;

    f.fd = m_canType->currentIndex() > 0;
    f.brs = m_canType->currentIndex() == 2;
    f.remote = !f.fd && m_frameFormat->currentIndex() == 1;

    QString dataText = m_data->text();
    dataText.remove(QLatin1Char(' '));
    if (dataText.size() % 2 != 0) {
        *error = QStringLiteral("数据的十六进制字符个数必须为偶数");
        return false;
    }
    f.data = QByteArray::fromHex(dataText.toLatin1());
    const int max = f.fd ? 64 : 8;
    if (f.data.size() > max) {
        *error = QStringLiteral("数据长度超过 %1 字节").arg(max);
        return false;
    }
    if (f.fd)
        f.data.append(QByteArray(CanUtil::roundUpFdLen(f.data.size()) - f.data.size(), '\0'));
    f.channel = m_channel->current().channel;
    f.tx = true;
    return true;
}

void SendWidget::startSending()
{
    if (!m_ready || m_timer.isActive())
        return;

    QString error;
    if (!buildFrame(m_current, &error)) {
        emit message(error);
        return;
    }

    m_total = m_count->value();
    m_remaining = m_total;
    m_timer.setInterval(m_interval->value());
    m_timer.start();
    updateUi();
    onTick(); // 第一帧立即发送
}

void SendWidget::stopSending()
{
    m_timer.stop();
    m_remaining = 0;
    updateUi();
}

void SendWidget::incrementData(QByteArray &data)
{
    for (int i = data.size() - 1; i >= 0; --i) {
        data[i] = char(quint8(data.at(i)) + 1);
        if (data.at(i) != '\0')
            break;
    }
}

void SendWidget::onTick()
{
    // 间隔为 0 时每个事件循环批量发送，避免界面卡死
    int burst = m_interval->value() == 0 ? 100 : 1;
    while (burst-- > 0 && m_remaining > 0) {
        bool accepted = false;
        emit frameReady(m_current, &accepted);
        if (!accepted) {
            stopSending();
            emit message(QStringLiteral("发送失败，已停止"));
            return;
        }
        --m_remaining;

        if (m_idInc->isChecked())
            m_current.id = (m_current.id + 1) & (m_current.extended ? 0x1FFFFFFF : 0x7FF);
        if (m_dataInc->isChecked() && !m_current.remote)
            incrementData(m_current.data);
    }

    if (m_total > 1)
        m_progress->setText(QStringLiteral("已发送 %1 / %2").arg(m_total - m_remaining).arg(m_total));
    else
        m_progress->clear();

    if (m_remaining <= 0) {
        m_timer.stop();
        updateUi();
    }
}
