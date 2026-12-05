#include "cyphalpublishwidget.h"

#include "cyphal.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QtMath>

#include <cstring>

CyphalPublishWidget::CyphalPublishWidget(QWidget *parent)
    : QWidget(parent)
{
    QSettings s;
    s.beginGroup(QStringLiteral("cyphalPublish"));

    m_channel = new ChannelSelector;
    m_nodeId = new QSpinBox;
    m_nodeId->setRange(0, 127);
    m_nodeId->setValue(s.value(QStringLiteral("nodeId"), 42).toInt());
    m_priority = new QComboBox;
    for (const char *p : {"0 Exceptional", "1 Immediate", "2 Fast", "3 High", "4 Nominal", "5 Low", "6 Slow", "7 Optional"})
        m_priority->addItem(QString::fromLatin1(p));
    m_priority->setCurrentIndex(s.value(QStringLiteral("priority"), int(Cyphal::Nominal)).toInt());
    m_frameInfo = new QLabel;
    m_frameInfo->setObjectName(QStringLiteral("hintLabel"));

    // Heartbeat
    m_hbEnable = new QCheckBox(QStringLiteral("Heartbeat（主题 7509，每秒 1 次）"));
    m_hbEnable->setChecked(s.value(QStringLiteral("heartbeat"), true).toBool());
    m_hbHealth = new QComboBox;
    m_hbHealth->addItems({QStringLiteral("0 正常 NOMINAL"), QStringLiteral("1 建议 ADVISORY"),
                          QStringLiteral("2 注意 CAUTION"), QStringLiteral("3 警告 WARNING")});
    m_hbMode = new QComboBox;
    m_hbMode->addItems({QStringLiteral("0 运行 OPERATIONAL"), QStringLiteral("1 初始化 INITIALIZATION"),
                        QStringLiteral("2 维护 MAINTENANCE"), QStringLiteral("3 软件更新 SOFTWARE_UPDATE")});
    m_hbVendor = new QSpinBox;
    m_hbVendor->setRange(0, 255);

    // 自定义主题
    m_customEnable = new QCheckBox(QStringLiteral("自定义主题"));
    m_customEnable->setChecked(s.value(QStringLiteral("custom"), false).toBool());
    m_customSubject = new QSpinBox;
    m_customSubject->setRange(0, 8191);
    m_customSubject->setValue(s.value(QStringLiteral("customSubject"), 1000).toInt());
    m_customPeriod = new QSpinBox;
    m_customPeriod->setRange(10, 60000);
    m_customPeriod->setSingleStep(10);
    m_customPeriod->setSuffix(QStringLiteral(" ms"));
    m_customPeriod->setValue(s.value(QStringLiteral("customPeriod"), 100).toInt());
    auto *customHint = new QLabel(QStringLiteral("载荷 20 字节：u32 计数 + float32×4（周期 10 s 的正弦，相位依次错开 90°）。"
                                                 "CAN 下为 4 帧多帧传输（加 2 字节 CRC，每帧 7 字节），CAN FD 下单帧"));
    customHint->setObjectName(QStringLiteral("hintLabel"));
    customHint->setWordWrap(true);

    m_startBtn = new QPushButton(QStringLiteral("开始发布"));
    m_startBtn->setObjectName(QStringLiteral("primaryButton"));
    m_stopBtn = new QPushButton(QStringLiteral("停止"));
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("hintLabel"));

    // 布局
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(QStringLiteral("通道:")));
    top->addWidget(m_channel);
    top->addSpacing(12);
    top->addWidget(new QLabel(QStringLiteral("节点 ID:")));
    top->addWidget(m_nodeId);
    top->addSpacing(12);
    top->addWidget(new QLabel(QStringLiteral("优先级:")));
    top->addWidget(m_priority);
    top->addSpacing(12);
    top->addWidget(m_frameInfo);
    top->addStretch();

    auto *hbBox = new QGroupBox;
    auto *hb = new QHBoxLayout(hbBox);
    hb->addWidget(m_hbEnable);
    hb->addSpacing(12);
    hb->addWidget(new QLabel(QStringLiteral("健康:")));
    hb->addWidget(m_hbHealth);
    hb->addWidget(new QLabel(QStringLiteral("模式:")));
    hb->addWidget(m_hbMode);
    hb->addWidget(new QLabel(QStringLiteral("厂商状态:")));
    hb->addWidget(m_hbVendor);
    hb->addStretch();

    auto *cBox = new QGroupBox;
    auto *cg = new QGridLayout(cBox);
    cg->addWidget(m_customEnable, 0, 0);
    cg->addWidget(new QLabel(QStringLiteral("主题 ID:")), 0, 1);
    cg->addWidget(m_customSubject, 0, 2);
    cg->addWidget(new QLabel(QStringLiteral("周期:")), 0, 3);
    cg->addWidget(m_customPeriod, 0, 4);
    cg->setColumnStretch(5, 1);
    cg->addWidget(customHint, 1, 0, 1, 6);

    auto *btns = new QHBoxLayout;
    btns->addWidget(m_startBtn);
    btns->addWidget(m_stopBtn);
    btns->addWidget(m_status);
    btns->addStretch();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    layout->addLayout(top);
    layout->addWidget(hbBox);
    layout->addWidget(cBox);
    layout->addLayout(btns);
    layout->addStretch();

    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, &CyphalPublishWidget::onTick);
    connect(m_startBtn, &QPushButton::clicked, this, &CyphalPublishWidget::start);
    connect(m_stopBtn, &QPushButton::clicked, this, &CyphalPublishWidget::stop);
    connect(m_channel, &ChannelSelector::targetChanged, this, &CyphalPublishWidget::onTargetChanged);
    // 设置记下来，下次打开沿用
    auto save = [this] {
        QSettings st;
        st.beginGroup(QStringLiteral("cyphalPublish"));
        st.setValue(QStringLiteral("nodeId"), m_nodeId->value());
        st.setValue(QStringLiteral("priority"), m_priority->currentIndex());
        st.setValue(QStringLiteral("heartbeat"), m_hbEnable->isChecked());
        st.setValue(QStringLiteral("custom"), m_customEnable->isChecked());
        st.setValue(QStringLiteral("customSubject"), m_customSubject->value());
        st.setValue(QStringLiteral("customPeriod"), m_customPeriod->value());
    };
    connect(m_nodeId, QOverload<int>::of(&QSpinBox::valueChanged), this, save);
    connect(m_priority, QOverload<int>::of(&QComboBox::currentIndexChanged), this, save);
    connect(m_hbEnable, &QCheckBox::toggled, this, save);
    connect(m_customEnable, &QCheckBox::toggled, this, save);
    connect(m_customSubject, QOverload<int>::of(&QSpinBox::valueChanged), this, save);
    connect(m_customPeriod, QOverload<int>::of(&QSpinBox::valueChanged), this, save);

    updateUi();
}

void CyphalPublishWidget::setTargets(const QVector<SendTarget> &targets)
{
    m_channel->setTargets(targets);
    onTargetChanged();
}

void CyphalPublishWidget::onTargetChanged()
{
    const SendTarget t = m_channel->current();
    if (m_timer.isActive() && (!t.canSend || t.channel != m_activeChannel)) {
        stop();
        emit message(QStringLiteral("通道已停止，Cyphal 发布已停止"));
    }
    updateUi();
}

void CyphalPublishWidget::updateUi()
{
    const SendTarget t = m_channel->current();
    const bool running = m_timer.isActive();
    m_startBtn->setEnabled(t.canSend && !running);
    m_stopBtn->setEnabled(running);
    m_channel->setEnabled(!running);
    m_nodeId->setEnabled(!running);
    m_frameInfo->setText(t.channel < 0 ? QString()
                         : t.fd ? QStringLiteral("CAN FD 帧（MTU 64，BRS）") : QStringLiteral("经典 CAN 帧（MTU 8）"));
}

void CyphalPublishWidget::start()
{
    const SendTarget t = m_channel->current();
    if (!t.canSend || m_timer.isActive())
        return;
    if (!m_hbEnable->isChecked() && !m_customEnable->isChecked()) {
        emit message(QStringLiteral("没有勾选要发布的主题"));
        return;
    }
    m_activeChannel = t.channel;
    m_clock.start();
    m_nextHeartbeat = 0;
    m_nextCustom = 0;
    m_transfers = m_frames = 0;
    m_timer.start();
    updateUi();
    onTick();
}

void CyphalPublishWidget::stop()
{
    m_timer.stop();
    updateUi();
}

bool CyphalPublishWidget::publish(int subject, const QByteArray &payload, quint8 &transferId)
{
    const SendTarget t = m_channel->current();
    const quint32 id = Cyphal::messageId(m_priority->currentIndex(), subject, m_nodeId->value());
    const QVector<CanFrame> frames = Cyphal::encodeTransfer(id, payload, transferId, t.fd, true);
    transferId = quint8((transferId + 1) & 0x1F);
    for (CanFrame f : frames) {
        f.channel = t.channel;
        f.tx = true;
        bool accepted = false;
        emit frameReady(f, &accepted);
        if (!accepted)
            return false;
        ++m_frames;
    }
    ++m_transfers;
    return true;
}

void CyphalPublishWidget::onTick()
{
    const qint64 now = m_clock.elapsed();
    bool ok = true;
    if (m_hbEnable->isChecked() && now >= m_nextHeartbeat) {
        m_nextHeartbeat += 1000;
        const QByteArray p = Cyphal::heartbeat(quint32(now / 1000), m_hbHealth->currentIndex(), m_hbMode->currentIndex(),
                                               quint8(m_hbVendor->value()));
        ok = publish(Cyphal::HeartbeatSubject, p, m_hbTid);
    }
    if (ok && m_customEnable->isChecked() && now >= m_nextCustom) {
        m_nextCustom += m_customPeriod->value();
        if (m_nextCustom < now)   // 跟不上时不追赶
            m_nextCustom = now + m_customPeriod->value();
        QByteArray p(20, '\0');
        const quint32 n = m_counter++;
        std::memcpy(p.data(), &n, 4);   // 小端（x86 / ARM 均为小端）
        for (int i = 0; i < 4; ++i) {
            const float v = float(qSin(2.0 * M_PI * (double(now % 10000) / 10000.0) + i * M_PI / 2.0));
            std::memcpy(p.data() + 4 + 4 * i, &v, 4);
        }
        ok = publish(m_customSubject->value(), p, m_customTid);
    }
    if (!ok) {
        stop();
        emit message(QStringLiteral("Cyphal 发布失败（通道拒绝发送），已停止"));
        return;
    }
    m_status->setText(QStringLiteral("已发布 %1 次传输 / %2 帧").arg(m_transfers).arg(m_frames));
}
