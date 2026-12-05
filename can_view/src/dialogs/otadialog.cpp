#include "otadialog.h"

#include "u2c2_proto.h"

#include <QApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

OtaDialog::OtaDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("固件升级 (OTA)"));
    resize(640, 520);

    m_device = new QLabel;
    m_device->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"));
    auto *devBox = new QGroupBox(QStringLiteral("设备"));
    auto *devLayout = new QHBoxLayout(devBox);
    devLayout->addWidget(m_device, 1);
    devLayout->addWidget(m_refreshBtn, 0, Qt::AlignTop);

    m_file = new QLineEdit;
    m_file->setPlaceholderText(QStringLiteral("选择 app.bin 或 app.hex"));
    m_browseBtn = new QPushButton(QStringLiteral("浏览…"));
    m_image = new QLabel;
    m_image->setObjectName(QStringLiteral("hintLabel"));
    auto *fileRow = new QHBoxLayout;
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(m_browseBtn);
    auto *imgBox = new QGroupBox(QStringLiteral("固件文件"));
    auto *imgLayout = new QVBoxLayout(imgBox);
    imgLayout->addLayout(fileRow);
    imgLayout->addWidget(m_image);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(500);

    m_startBtn = new QPushButton(QStringLiteral("开始升级"));
    m_startBtn->setObjectName(QStringLiteral("primaryButton"));
    m_confirmBtn = new QPushButton(QStringLiteral("确认当前固件"));
    m_confirmBtn->setToolTip(QStringLiteral("试运行中的新固件通常会在连接 3 秒后自动确认；未确认的固件会在 3 次重启后回滚"));
    m_closeBtn = new QPushButton(QStringLiteral("关闭"));
    auto *btnRow = new QHBoxLayout;
    btnRow->addWidget(m_confirmBtn);
    btnRow->addStretch();
    btnRow->addWidget(m_startBtn);
    btnRow->addWidget(m_closeBtn);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(devBox);
    layout->addWidget(imgBox);
    layout->addWidget(m_progress);
    layout->addWidget(m_log, 1);
    layout->addLayout(btnRow);

    connect(m_refreshBtn, &QPushButton::clicked, this, &OtaDialog::refreshDevice);
    connect(m_browseBtn, &QPushButton::clicked, this, &OtaDialog::browse);
    connect(m_file, &QLineEdit::editingFinished, this, [this] { loadImage(m_file->text()); });
    connect(m_startBtn, &QPushButton::clicked, this, &OtaDialog::startUpdate);
    connect(m_confirmBtn, &QPushButton::clicked, this, &OtaDialog::confirmRunning);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::reject);

    const QString last = QSettings().value(QStringLiteral("ota/lastFile")).toString();
    if (!last.isEmpty() && QFileInfo::exists(last)) {
        m_file->setText(last);
        loadImage(last);
    }
    refreshDevice();
}

void OtaDialog::log(const QString &text)
{
    m_log->appendPlainText(QStringLiteral("%1  %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss")), text));
}

void OtaDialog::setBusy(bool busy)
{
    m_busy = busy;
    m_refreshBtn->setEnabled(!busy);
    m_browseBtn->setEnabled(!busy);
    m_file->setEnabled(!busy);
    m_closeBtn->setEnabled(!busy);
    m_startBtn->setEnabled(!busy && m_imageOk && m_deviceOk);
    if (busy)
        m_confirmBtn->setEnabled(false);
    if (busy)
        QApplication::setOverrideCursor(Qt::BusyCursor);
    else
        QApplication::restoreOverrideCursor();
}

void OtaDialog::refreshDevice()
{
    OtaClient ota;
    QString error;
    OtaClient::DeviceState st;
    m_deviceOk = false;
    m_confirmBtn->setEnabled(false);

    if (!ota.open(QString(), &error) || !ota.readState(&st, &error)) {
        m_device->setText(QStringLiteral("<span style='color:#d03030'>%1</span>").arg(error.toHtmlEscaped()));
    } else if (!st.otaSupported || st.bootloaderVersion == 0) {
        m_device->setText(QStringLiteral("序列号 %1　固件 %2<br><span style='color:#d03030'>该固件不支持 OTA，或没有烧录 bootloader（需先用 ST-Link 烧录 bootloader.hex + app.hex）</span>")
                              .arg(st.serial, OtaClient::versionText(st.fwVersion)));
    } else {
        m_deviceOk = true;
        m_device->setText(QStringLiteral("序列号 %1<br>运行固件 <b>%2</b>　bootloader %3<br>状态：%4<br>上次升级：%5%6")
                              .arg(st.serial, OtaClient::versionText(st.fwVersion), OtaClient::versionText(st.bootloaderVersion),
                                   OtaClient::stateText(st.state), OtaClient::resultText(st.result),
                                   st.storedVersion ? QStringLiteral("　（下载区保存着 %1）").arg(OtaClient::versionText(st.storedVersion)) : QString()));
        m_confirmBtn->setEnabled(st.state == U2C2_OTA_TRIAL);
    }
    m_startBtn->setEnabled(m_imageOk && m_deviceOk && !m_busy);
}

void OtaDialog::browse()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择固件"), m_file->text(),
                                                      QStringLiteral("应用固件 (*.bin *.hex);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    m_file->setText(path);
    loadImage(path);
}

void OtaDialog::loadImage(const QString &path)
{
    QString error;
    m_imageOk = !path.isEmpty() && OtaClient::loadImage(path, &m_img, &error);
    if (m_imageOk) {
        m_image->setText(QStringLiteral("%1 %2　%3 字节　CRC32 %4　构建于 %5")
                             .arg(m_img.name.isEmpty() ? QStringLiteral("(无版本信息)") : m_img.name,
                                  m_img.version ? OtaClient::versionText(m_img.version) : QString())
                             .arg(m_img.data.size()).arg(m_img.crc32, 8, 16, QLatin1Char('0')).arg(m_img.build));
        QSettings().setValue(QStringLiteral("ota/lastFile"), path);
    } else {
        m_image->setText(path.isEmpty() ? QString() : QStringLiteral("<span style='color:#d03030'>%1</span>").arg(error.toHtmlEscaped()));
    }
    m_startBtn->setEnabled(m_imageOk && m_deviceOk && !m_busy);
}

void OtaDialog::startUpdate()
{
    if (!m_imageOk || !m_deviceOk)
        return;
    if (QMessageBox::question(this, windowTitle(),
                              QStringLiteral("将固件 %1 写入设备并重启安装。\n\n升级过程中请勿拔出设备；如果新固件无法正常启动，设备会自动回滚到当前版本。\n\n继续吗？")
                                  .arg(OtaClient::versionText(m_img.version)))
        != QMessageBox::Yes)
        return;

    setBusy(true);
    m_log->clear();
    m_progress->setValue(0);
    log(QStringLiteral("开始升级到 %1（%2 字节）").arg(OtaClient::versionText(m_img.version)).arg(m_img.data.size()));

    OtaClient ota;
    QString error;
    int lastLogged = -1;
    const bool ok = ota.open(QString(), &error) && ota.update(m_img, [&](int percent, const QString &msg) {
        m_progress->setValue(percent);
        if (percent < 5 || percent >= 90 || percent / 20 != lastLogged / 20) {
            log(msg);
            lastLogged = percent;
        }
        QApplication::processEvents();
    }, &error);

    if (ok) {
        log(QStringLiteral("升级成功"));
    } else {
        log(QStringLiteral("失败：%1").arg(error));
        QMessageBox::warning(this, windowTitle(), QStringLiteral("升级失败：%1").arg(error));
    }
    ota.close();
    setBusy(false);
    refreshDevice();
}

void OtaDialog::confirmRunning()
{
    OtaClient ota;
    QString error;
    if (!ota.open(QString(), &error) || !ota.confirm(&error))
        QMessageBox::warning(this, windowTitle(), QStringLiteral("确认失败：%1").arg(error));
    else
        log(QStringLiteral("已确认当前固件"));
    ota.close();
    refreshDevice();
}
