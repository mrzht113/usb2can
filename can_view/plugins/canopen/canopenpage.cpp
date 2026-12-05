#include "canopenpage.h"

#include "canopen_ota.h"
#include "sdo_client.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

CanOpenPage::CanOpenPage(CanViewHost *host, QWidget *parent)
    : QWidget(parent)
    , m_host(host)
{
    m_sdo = new SdoClient;
    m_sdo->setSender([this](const CanFrame &frame) {
        CanViewBus *bus = currentBus();
        return bus && bus->send(frame);
    });

    // ---- 通道与节点
    m_channel = new QComboBox;
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"));
    auto *channelRow = new QHBoxLayout;
    channelRow->addWidget(m_channel, 1);
    channelRow->addWidget(m_refreshBtn);

    m_node = new QSpinBox;
    m_node->setRange(1, 127);
    m_readBtn = new QPushButton(QStringLiteral("读取设备"));
    auto *nodeRow = new QHBoxLayout;
    nodeRow->addWidget(m_node);
    nodeRow->addWidget(m_readBtn);
    nodeRow->addStretch();

    m_device = new QLabel(QStringLiteral("（未读取）"));
    m_device->setWordWrap(true);
    m_device->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *devForm = new QFormLayout;
    devForm->addRow(QStringLiteral("通道:"), channelRow);
    devForm->addRow(QStringLiteral("节点:"), nodeRow);
    devForm->addRow(QStringLiteral("设备:"), m_device);
    auto *devBox = new QGroupBox(QStringLiteral("目标节点"));
    devBox->setLayout(devForm);

    // ---- 主站交接
    m_masterNode = new QSpinBox;
    m_masterNode->setRange(1, 127);
    m_masterNode->setValue(1);
    m_masterBtn = new QPushButton(QStringLiteral("主站接管"));
    m_masterBtn->setCheckable(true);
    auto *masterRow = new QHBoxLayout;
    masterRow->addWidget(m_masterNode);
    masterRow->addWidget(m_masterBtn);
    masterRow->addStretch();
    m_masterStatus = new QLabel(QStringLiteral("主站: 未检测"));
    m_masterStatus->setObjectName(QStringLiteral("hintLabel"));

    auto *masterForm = new QFormLayout;
    masterForm->addRow(QStringLiteral("主站节点:"), masterRow);
    masterForm->addRow(QStringLiteral("状态:"), m_masterStatus);
    auto *masterBox = new QGroupBox(QStringLiteral("主站交接（0x2002:00：1=让出总线，0=恢复）"));
    masterBox->setLayout(masterForm);

    // ---- 镜像与静默
    m_image = new QLineEdit;
    m_image->setPlaceholderText(QStringLiteral("app.bin（链接到 0x08008000 的 Release 固件）"));
    m_browseBtn = new QPushButton(QStringLiteral("浏览…"));
    auto *imageRow = new QHBoxLayout;
    imageRow->addWidget(m_image, 1);
    imageRow->addWidget(m_browseBtn);

    m_mute = new QLineEdit;
    m_mute->setPlaceholderText(QStringLiteral("74,91（升级前 NMT 预运行，可空）"));
    m_startBtn = new QPushButton(QStringLiteral("开始升级"));
    m_startBtn->setObjectName(QStringLiteral("primaryButton"));
    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);

    auto *otaForm = new QFormLayout;
    otaForm->addRow(QStringLiteral("镜像:"), imageRow);
    otaForm->addRow(QStringLiteral("静默节点:"), m_mute);
    otaForm->addRow(QString(), m_progress);
    otaForm->addRow(QString(), m_startBtn);
    auto *otaBox = new QGroupBox(QStringLiteral("CiA 302-3 固件升级（0x1F50 / 0x1F51）"));
    otaBox->setLayout(otaForm);

    // ---- 调试：RPDO 跑马灯
    m_marqueeNodes = new QLineEdit;
    m_marqueeNodes->setPlaceholderText(QStringLiteral("74,91,92"));
    m_marqueeInterval = new QSpinBox;
    m_marqueeInterval->setRange(20, 2000);
    m_marqueeInterval->setSuffix(QStringLiteral(" ms"));
    m_marqueeBtn = new QPushButton(QStringLiteral("跑马灯"));
    m_marqueeBtn->setCheckable(true);
    m_syncCheck = new QCheckBox(QStringLiteral("SYNC 同步"));
    m_syncCheck->setToolTip(QStringLiteral("把 RPDO1 改成同步型（0x1400:02=1），发完三帧 RPDO 再发 SYNC，"
                                           "三块板在同一个 SYNC 生效"));
    auto *marqueeRow = new QHBoxLayout;
    marqueeRow->addWidget(m_marqueeNodes, 1);
    marqueeRow->addWidget(m_marqueeInterval);
    marqueeRow->addWidget(m_syncCheck);
    marqueeRow->addWidget(m_marqueeBtn);
    auto *marqueeForm = new QFormLayout;
    marqueeForm->addRow(QStringLiteral("节点/间隔:"), marqueeRow);
    auto *marqueeBox = new QGroupBox(QStringLiteral("调试：RPDO 跑马灯（0x200+ID，DO 位循环）"));
    marqueeBox->setLayout(marqueeForm);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(600);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(devBox);
    layout->addWidget(masterBox);
    layout->addWidget(otaBox);
    layout->addWidget(marqueeBox);
    layout->addWidget(m_log, 1);

    m_ota = new CanOpenOta(m_sdo, [this](quint8 cmd, int node) {
        CanViewBus *bus = currentBus();
        if (!bus)
            return false;
        CanFrame f;
        f.id = 0x000;
        f.extended = false;
        f.data = QByteArray(1, char(cmd));
        f.data.append(char(node & 0x7F));
        return bus->send(f);
    });

    QSettings settings;
    m_node->setValue(settings.value(QStringLiteral("canopen/node"), 92).toInt());
    m_image->setText(settings.value(QStringLiteral("canopen/lastImage")).toString());
    m_mute->setText(settings.value(QStringLiteral("canopen/mute")).toString());
    m_marqueeNodes->setText(settings.value(QStringLiteral("canopen/marqueeNodes"),
                                           QStringLiteral("74,91,92")).toString());
    m_marqueeInterval->setValue(settings.value(QStringLiteral("canopen/marqueeInterval"), 120).toInt());
    m_syncCheck->setChecked(settings.value(QStringLiteral("canopen/marqueeSync"), false).toBool());

    m_marqueeTimer = new QTimer(this);
    connect(m_marqueeTimer, &QTimer::timeout, this, &CanOpenPage::sendMarqueeStep);

    m_masterTimer = new QTimer(this);
    m_masterTimer->setInterval(1000);
    connect(m_masterTimer, &QTimer::timeout, this, &CanOpenPage::updateMasterStatus);
    m_masterTimer->start();

    connect(m_refreshBtn, &QPushButton::clicked, this, &CanOpenPage::refreshChannels);
    connect(m_channel, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CanOpenPage::onChannelChanged);
    connect(m_readBtn, &QPushButton::clicked, this, &CanOpenPage::readInfo);
    connect(m_browseBtn, &QPushButton::clicked, this, &CanOpenPage::browseImage);
    connect(m_startBtn, &QPushButton::clicked, this, &CanOpenPage::startUpdate);
    connect(m_masterBtn, &QPushButton::toggled, this, &CanOpenPage::onMasterToggle);
    connect(m_marqueeBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on)
            startMarquee();
        else
            stopMarquee();
    });

    refreshChannels();
}

CanOpenPage::~CanOpenPage()
{
    if (m_marqueeSync) {
        QString error;
        configureRpdoSync(m_marqueeTargets, false, &error);
        m_marqueeSync = false;
    }
    releaseMasterOnExit();
    if (m_marqueeTimer && m_marqueeTimer->isActive()) {
        m_marqueeTimer->stop();
        if (m_host)
            m_host->setBusy(false);
    }
    for (CanViewBus *bus : m_buses)
        bus->setFrameHandler(nullptr);
    delete m_ota;
    delete m_sdo;
}

CanViewBus *CanOpenPage::currentBus() const
{
    const int index = m_channel->currentIndex();
    return (index >= 0 && index < m_buses.size()) ? m_buses.at(index) : nullptr;
}

void CanOpenPage::refreshChannels()
{
    for (CanViewBus *bus : m_buses)
        bus->setFrameHandler(nullptr);
    m_buses = m_host ? m_host->buses() : QVector<CanViewBus *>();

    const QSignalBlocker blocker(m_channel);
    m_channel->clear();
    for (CanViewBus *bus : m_buses)
        m_channel->addItem(bus->name());
    if (m_buses.isEmpty()) {
        m_device->setText(QStringLiteral("没有运行中的通道：先在主窗口添加设备并点“启动”。"));
    } else {
        m_channel->setCurrentIndex(0);
    }
    m_channel->setEnabled(!m_buses.isEmpty() && !m_masterHeld);
    onChannelChanged();
}

void CanOpenPage::onChannelChanged()
{
    for (CanViewBus *bus : m_buses)
        bus->setFrameHandler(nullptr);
    if (CanViewBus *bus = currentBus()) {
        bus->setFrameHandler([this](const CanFrame &frame) {
            // 主站心跳用于“接管”按钮的在线判断
            if (!frame.extended && frame.id == quint32(0x700 + m_masterNode->value()))
                m_masterSeen.restart();
            m_sdo->feed(frame);
        });
    }
    m_masterSeen.invalidate();
    updateMasterStatus();
}

void CanOpenPage::log(const QString &text)
{
    m_log->appendPlainText(QStringLiteral("%1  %2")
                               .arg(QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss")), text));
}

void CanOpenPage::readInfo()
{
    if (m_busy)
        return;
    if (!currentBus()) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("没有运行中的通道。"));
        return;
    }
    m_sdo->setNode(m_node->value());
    m_sdo->setTimeoutMs(800);
    log(QStringLiteral("读取节点 %1…").arg(m_node->value()));
    CanOpenInfo info;
    QString error;
    if (!m_ota->readInfo(&info, &error)) {
        m_device->setText(QStringLiteral("<span style='color:#d03030'>%1</span>").arg(error.toHtmlEscaped()));
        log(QStringLiteral("读取失败：%1").arg(error));
        return;
    }
    m_device->setText(QStringLiteral("<b>%1</b>  %2<br>产品 0x%3  序列号 0x%4<br>"
                                     "镜像 CRC 0x%5  OTA 状态 %6")
                          .arg(info.deviceName, info.swVersion)
                          .arg(info.productCode, 4, 16, QLatin1Char('0'))
                          .arg(info.serial, 8, 16, QLatin1Char('0'))
                          .arg(info.storedCrc, 8, 16, QLatin1Char('0'))
                          .arg(CanOpenOta::statusText(info.otaStatus)));
    log(QStringLiteral("节点 %1：%2 %3").arg(info.node).arg(info.deviceName, info.swVersion));
}

void CanOpenPage::browseImage()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择 CANopen 固件"),
                                                      m_image->text(),
                                                      QStringLiteral("应用固件 (*.bin);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    m_image->setText(path);
    QSettings().setValue(QStringLiteral("canopen/lastImage"), path);
}

void CanOpenPage::startUpdate()
{
    if (m_busy)
        return;
    if (!currentBus()) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("没有运行中的通道。"));
        return;
    }
    if (masterOnline() && !m_masterHeld) {
        QMessageBox::warning(this, QStringLiteral("CANopen 升级"),
                             QStringLiteral("检测到主站在线。请先点“主站接管”暂停主站，再升级。"));
        return;
    }

    QByteArray image;
    quint32 crc = 0;
    QString error;
    if (!CanOpenOta::loadImage(m_image->text(), &image, &crc, &error)) {
        QMessageBox::warning(this, windowTitle(), error);
        return;
    }

    QVector<int> mute;
    for (const QString &part : m_mute->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int node = part.trimmed().toInt(&ok);
        if (ok && node >= 1 && node <= 127)
            mute.append(node);
    }

    if (QMessageBox::question(this, QStringLiteral("CANopen 升级"),
                              QStringLiteral("把节点 %1 升级到 %2 字节的镜像（CRC32 0x%3）？\n\n"
                                             "过程：进 bootloader → 擦除 → 分段写 0x1F50 → 校验 → 启动。\n"
                                             "升级期间请勿关闭窗口或断开总线。")
                                  .arg(m_node->value())
                                  .arg(image.size())
                                  .arg(crc, 8, 16, QLatin1Char('0')))
        != QMessageBox::Yes)
        return;

    QSettings settings;
    settings.setValue(QStringLiteral("canopen/node"), m_node->value());
    settings.setValue(QStringLiteral("canopen/lastImage"), m_image->text());
    settings.setValue(QStringLiteral("canopen/mute"), m_mute->text());

    CanOpenUpdateParams params;
    params.node = m_node->value();
    params.image = image;
    params.imageName = QFileInfo(m_image->text()).fileName();
    params.imageCrc = crc;
    params.muteNodes = mute;
    params.quietMs = 500;

    setBusy(true);
    m_log->clear();
    m_progress->setValue(0);
    log(QStringLiteral("开始升级节点 %1：%2，%3 字节").arg(params.node).arg(params.imageName).arg(image.size()));

    auto progress = [this](int percent, const QString &text) {
        m_progress->setValue(percent);
        log(text);
    };
    QString updateError;
    const bool ok = m_ota->update(params, progress, &updateError);
    if (!mute.isEmpty()) {
        QString restoreError;
        if (!m_ota->restore(&restoreError))
            log(restoreError);
    }

    if (ok) {
        log(QStringLiteral("升级完成"));
    } else {
        log(QStringLiteral("升级失败：%1").arg(updateError));
        QMessageBox::warning(this, windowTitle(), QStringLiteral("升级失败：%1").arg(updateError));
    }
    setBusy(false);
    readInfo();
}

void CanOpenPage::setBusy(bool busy, bool keepMarqueeButton)
{
    m_busy = busy;
    m_refreshBtn->setEnabled(!busy);
    m_readBtn->setEnabled(!busy);
    m_browseBtn->setEnabled(!busy);
    m_startBtn->setEnabled(!busy && !m_buses.isEmpty());
    m_node->setEnabled(!busy);
    m_image->setEnabled(!busy);
    m_mute->setEnabled(!busy);
    m_marqueeNodes->setEnabled(!busy);
    m_marqueeInterval->setEnabled(!busy);
    m_syncCheck->setEnabled(!busy);
    m_marqueeBtn->setEnabled(!busy || keepMarqueeButton);
    m_channel->setEnabled(!busy && !m_buses.isEmpty() && !m_masterHeld);
    m_masterNode->setEnabled(!busy && !m_masterHeld);
    m_masterBtn->setEnabled(!busy);

    // 锁住主窗口的设备/发送/录制/切页；中间的报文表格照常刷新，可以滚动查看
    if (m_host)
        m_host->setBusy(busy, busy ? QStringLiteral("CANopen：正在执行，其他操作已锁定（报文照常显示）")
                                   : QString());

    // 忙的时候连停靠页也不能关（槽函数还在它里面跑）
    if (auto *dock = qobject_cast<QDockWidget *>(parentWidget())) {
        if (busy)
            dock->setFeatures(dock->features() & ~QDockWidget::DockWidgetClosable);
        else
            dock->setFeatures(dock->features() | QDockWidget::DockWidgetClosable);
    }
}

void CanOpenPage::startMarquee()
{
    if (m_busy)
        return;
    if (!currentBus()) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("没有运行中的通道。"));
        m_marqueeBtn->setChecked(false);
        return;
    }
    if (masterOnline() && !m_masterHeld) {
        QMessageBox::warning(this, windowTitle(),
                             QStringLiteral("检测到主站在线。请先点“主站接管”暂停主站，再发跑马灯。"));
        m_marqueeBtn->setChecked(false);
        return;
    }

    m_marqueeTargets.clear();
    for (const QString &part : m_marqueeNodes->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int node = part.trimmed().toInt(&ok);
        if (ok && node >= 1 && node <= 127)
            m_marqueeTargets.append(node);
    }
    if (m_marqueeTargets.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("节点列表为空。"));
        m_marqueeBtn->setChecked(false);
        return;
    }

    QSettings().setValue(QStringLiteral("canopen/marqueeNodes"), m_marqueeNodes->text());
    QSettings().setValue(QStringLiteral("canopen/marqueeInterval"), m_marqueeInterval->value());
    QSettings().setValue(QStringLiteral("canopen/marqueeSync"), m_syncCheck->isChecked());

    // 同步模式：先把三块板的 RPDO1 改成“每来一个 SYNC 生效一次”，
    // 之后每步发完 RPDO 再发 SYNC，三块板在同一个 SYNC 沿一起更新 DO。
    m_marqueeSync = m_syncCheck->isChecked();
    if (m_marqueeSync) {
        QString syncError;
        if (!configureRpdoSync(m_marqueeTargets, true, &syncError)) {
            QString ignored;
            configureRpdoSync(m_marqueeTargets, false, &ignored);
            QMessageBox::warning(this, windowTitle(),
                                 QStringLiteral("切换 RPDO 同步模式失败：%1").arg(syncError));
            m_marqueeSync = false;
            m_marqueeBtn->setChecked(false);
            return;
        }
        log(QStringLiteral("SYNC 同步：%1 块板 RPDO1 已改为同步型（0x1400:02=1）").arg(m_marqueeTargets.size()));
    }

    m_marqueeStep = 0;
    setBusy(true, true);
    m_marqueeBtn->setText(QStringLiteral("停止跑马灯"));
    m_marqueeTimer->start(m_marqueeInterval->value());
    log(QStringLiteral("跑马灯开始：节点 %1，间隔 %2 ms%3")
            .arg(m_marqueeNodes->text())
            .arg(m_marqueeInterval->value())
            .arg(m_marqueeSync ? QStringLiteral("，SYNC 同步") : QString()));
}

void CanOpenPage::stopMarquee()
{
    if (m_marqueeTimer->isActive())
        m_marqueeTimer->stop();
    if (m_marqueeSync) {
        QString error;
        if (configureRpdoSync(m_marqueeTargets, false, &error))
            log(QStringLiteral("SYNC 同步结束：RPDO1 恢复事件驱动（0x1400:02=254）"));
        else
            log(QStringLiteral("恢复 RPDO1 为事件驱动失败：%1").arg(error));
        m_marqueeSync = false;
    }
    if (m_busy) {
        setBusy(false);
        log(QStringLiteral("跑马灯停止"));
    }
    m_marqueeBtn->setText(QStringLiteral("跑马灯"));
    if (m_marqueeBtn->isChecked()) {
        const QSignalBlocker blocker(m_marqueeBtn);
        m_marqueeBtn->setChecked(false);
    }
}

void CanOpenPage::sendMarqueeStep()
{
    CanViewBus *bus = currentBus();
    if (!bus) {
        stopMarquee();
        m_marqueeBtn->setChecked(false);
        return;
    }
    if (m_marqueeSync) {
        // 三块板同一位图；RPDO 先到、SYNC 后到，三个节点在同一个 SYNC 沿一起生效
        const int bit = m_marqueeStep % 8;
        for (int node : m_marqueeTargets) {
            CanFrame f;
            f.id = quint32(0x200 + node);
            f.extended = false;
            f.data = QByteArray(4, '\0');
            f.data[0] = char(1 << bit);
            bus->send(f);
        }
        CanFrame sync;
        sync.id = 0x80;
        sync.extended = false;
        sync.data.clear();
        bus->send(sync);
    } else {
        for (int i = 0; i < m_marqueeTargets.size(); ++i) {
            const int bit = (m_marqueeStep + i * 2) % 8;
            CanFrame f;
            f.id = quint32(0x200 + m_marqueeTargets.at(i));
            f.extended = false;
            f.data = QByteArray(4, '\0');
            f.data[0] = char(1 << bit);
            bus->send(f);
        }
    }
    ++m_marqueeStep;
}

bool CanOpenPage::masterOnline() const
{
    return m_masterSeen.isValid() && m_masterSeen.elapsed() < 3000;
}

bool CanOpenPage::writeMasterControl(int value, QString *error)
{
    if (!currentBus()) {
        *error = QStringLiteral("没有运行中的通道");
        return false;
    }
    const int target = m_node->value();
    m_sdo->setNode(m_masterNode->value());
    m_sdo->setTimeoutMs(800);
    const bool ok = m_sdo->write(0x2002, 0, QByteArray(1, char(value)), error);
    m_sdo->setNode(target);
    return ok;
}

bool CanOpenPage::configureRpdoSync(const QVector<int> &nodes, bool sync, QString *error)
{
    if (!currentBus()) {
        *error = QStringLiteral("没有运行中的通道");
        return false;
    }
    const int target = m_node->value();
    m_sdo->setTimeoutMs(800);
    for (int node : nodes) {
        m_sdo->setNode(node);
        // 0x1400:02 = 1：同步型，每个 SYNC 生效一次；254：事件驱动（原来的配置）
        if (!m_sdo->write(0x1400, 2, QByteArray(1, char(sync ? 1 : 254)), error)) {
            m_sdo->setNode(target);
            return false;
        }
    }
    m_sdo->setNode(target);
    return true;
}

void CanOpenPage::onMasterToggle(bool on)
{
    if (m_busy) {
        const QSignalBlocker blocker(m_masterBtn);
        m_masterBtn->setChecked(!on);
        return;
    }

    if (on) {
        QString error;
        if (!writeMasterControl(1, &error)) {
            QMessageBox::warning(this, QStringLiteral("主站接管"),
                                 QStringLiteral("写 0x2002:01 失败：%1\n\n"
                                                "主站固件需要本版本（带远程接管对象）。").arg(error));
            const QSignalBlocker blocker(m_masterBtn);
            m_masterBtn->setChecked(false);
            return;
        }
        m_masterHeld = true;
        m_masterBtn->setText(QStringLiteral("交还主站"));
        m_channel->setEnabled(false);
        m_masterNode->setEnabled(false);
        log(QStringLiteral("已接管主站（节点 %1）：demo RPDO / SYNC / SDO 轮询已暂停").arg(m_masterNode->value()));
    } else {
        QString error;
        if (!writeMasterControl(0, &error)) {
            QMessageBox::warning(this, QStringLiteral("交还主站"),
                                 QStringLiteral("写 0x2002:01=0 失败：%1\n主站仍处于暂停状态，请重试。").arg(error));
            const QSignalBlocker blocker(m_masterBtn);
            m_masterBtn->setChecked(true);
            return;
        }
        m_masterHeld = false;
        m_masterBtn->setText(QStringLiteral("主站接管"));
        m_channel->setEnabled(!m_buses.isEmpty());
        m_masterNode->setEnabled(true);
        log(QStringLiteral("已交还主站（节点 %1）：demo RPDO / SYNC 恢复").arg(m_masterNode->value()));
    }
    updateMasterStatus();
}

void CanOpenPage::updateMasterStatus()
{
    const bool online = masterOnline();
    QString text;
    QString color;
    if (m_masterHeld) {
        text = QStringLiteral("已接管（节点 %1，demo/SYNC 暂停）").arg(m_masterNode->value());
        color = online ? QStringLiteral("#2e9e5b") : QStringLiteral("#d07a1e");
        if (!online)
            text += QStringLiteral("；主站心跳已丢失");
    } else if (online) {
        text = QStringLiteral("在线（节点 %1）；升级/下发前请先“主站接管”").arg(m_masterNode->value());
        color = QStringLiteral("#d07a1e");
    } else {
        text = QStringLiteral("离线（节点 %1）；可以直接操作总线").arg(m_masterNode->value());
        color = QStringLiteral("#7a828c");
    }
    m_masterStatus->setText(text);
    m_masterStatus->setStyleSheet(QStringLiteral("color:%1").arg(color));
}

void CanOpenPage::releaseMasterOnExit()
{
    if (!m_masterHeld)
        return;
    QString error;
    if (writeMasterControl(0, &error)) {
        log(QStringLiteral("页面关闭：已交还主站"));
        m_masterHeld = false;
    } else {
        log(QStringLiteral("页面关闭：交还主站失败（%1），主站保持暂停，需重新接管后交还或给它断电重启").arg(error));
    }
}

