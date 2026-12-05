#include "recordwidget.h"

#include "framerecorder.h"
#include "frameplayer.h"
#include "recordfile.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

RecordWidget::RecordWidget(QWidget *parent)
    : QWidget(parent)
    , m_recorder(new FrameRecorder(this))
    , m_player(new FramePlayer(this))
{
    QStyle *s = style();

    // 录制
    m_btnRecord = new QPushButton(QStringLiteral("● 开始录制"));
    m_btnRecord->setToolTip(QStringLiteral("把所有通道收发的帧（含错误帧）录进 .canrec 文件（SQLite 数据库）"));
    m_btnRecordDir = new QPushButton(s->standardIcon(QStyle::SP_DirOpenIcon), QStringLiteral("录制目录"));
    m_lblRecord = new QLabel(QStringLiteral("未录制"));
    m_lblRecord->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *recBox = new QGroupBox(QStringLiteral("录制"));
    auto *recRow = new QHBoxLayout(recBox);
    recRow->addWidget(m_btnRecord);
    recRow->addWidget(m_btnRecordDir);
    recRow->addWidget(m_lblRecord, 1);

    // 回放
    m_btnOpen = new QPushButton(s->standardIcon(QStyle::SP_DialogOpenButton), QStringLiteral("打开录制文件"));
    m_lblFile = new QLabel(QStringLiteral("未打开"));
    m_lblFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_btnPlay = new QPushButton(s->standardIcon(QStyle::SP_MediaPlay), QStringLiteral("播放"));
    m_btnStop = new QPushButton(s->standardIcon(QStyle::SP_MediaStop), QStringLiteral("停止"));
    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setRange(0, 1000);
    m_lblTime = new QLabel(QStringLiteral("00:00.000 / 00:00.000"));
    m_lblTime->setMinimumWidth(170);

    m_speed = new QComboBox;
    for (double v : {0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 100.0})
        m_speed->addItem(QStringLiteral("%1x").arg(v), v);
    m_speed->addItem(QStringLiteral("尽快"), 0.0);
    m_speed->setCurrentIndex(m_speed->findData(1.0));
    m_loop = new QCheckBox(QStringLiteral("循环"));
    m_direction = new QComboBox;
    m_direction->addItems({QStringLiteral("全部帧"), QStringLiteral("只回放接收帧"), QStringLiteral("只回放发送帧")});
    m_output = new QComboBox;
    m_output->setMinimumWidth(200);
    m_output->setToolTip(QStringLiteral("只显示：放进 CAN 视图（时间标识列是录制时间）\n"
                                        "发送到通道：从该通道发到总线上，显示的是设备实际发出的帧；错误帧不发送"));
    setTargets({});

    auto *playBox = new QGroupBox(QStringLiteral("回放"));
    auto *pv = new QVBoxLayout(playBox);
    auto *row1 = new QHBoxLayout;
    row1->addWidget(m_btnOpen);
    row1->addWidget(m_lblFile, 1);
    auto *row2 = new QHBoxLayout;
    row2->addWidget(m_btnPlay);
    row2->addWidget(m_btnStop);
    row2->addWidget(m_slider, 1);
    row2->addWidget(m_lblTime);
    auto *row3 = new QHBoxLayout;
    row3->addWidget(new QLabel(QStringLiteral("速度:")));
    row3->addWidget(m_speed);
    row3->addWidget(m_loop);
    row3->addSpacing(12);
    row3->addWidget(m_direction);
    row3->addSpacing(12);
    row3->addWidget(new QLabel(QStringLiteral("输出:")));
    row3->addWidget(m_output);
    row3->addStretch(1);
    pv->addLayout(row1);
    pv->addLayout(row2);
    pv->addLayout(row3);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(recBox);
    lay->addWidget(playBox);
    lay->addStretch(1);

    connect(m_btnRecord, &QPushButton::clicked, this, &RecordWidget::toggleRecording);
    connect(m_btnRecordDir, &QPushButton::clicked, this, [] {
        QDir().mkpath(RecordFile::defaultDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(RecordFile::defaultDir()));
    });
    connect(m_recorder, &FrameRecorder::failed, this, [this](const QString &e) {
        stopRecording();
        emit message(e);
    });
    m_statusTimer.setInterval(500);
    connect(&m_statusTimer, &QTimer::timeout, this, &RecordWidget::updateRecordStatus);

    connect(m_btnOpen, &QPushButton::clicked, this, &RecordWidget::choosePlayback);
    connect(m_btnPlay, &QPushButton::clicked, this, [this] {
        if (m_player->isPlaying())
            m_player->pause();
        else
            play();
    });
    connect(m_btnStop, &QPushButton::clicked, m_player, &FramePlayer::stop);
    connect(m_speed, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] { m_player->setSpeed(m_speed->currentData().toDouble()); });
    connect(m_loop, &QCheckBox::toggled, m_player, &FramePlayer::setLoop);
    connect(m_slider, &QSlider::sliderPressed, this, [this] { m_sliderHeld = true; });
    connect(m_slider, &QSlider::sliderReleased, this, [this] {
        m_sliderHeld = false;
        const FramePlayer::Info &i = m_player->info();
        m_player->seek(i.firstUs + i.durationUs() * m_slider->value() / 1000);
    });
    connect(m_player, &FramePlayer::framesReady, this, &RecordWidget::onPlayerFrames);
    connect(m_player, &FramePlayer::positionChanged, this, &RecordWidget::onPosition);
    connect(m_player, &FramePlayer::stateChanged, this, [this](bool playing) {
        m_btnPlay->setIcon(style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
        m_btnPlay->setText(playing ? QStringLiteral("暂停") : QStringLiteral("播放"));
        m_btnOpen->setEnabled(!playing);
    });
    connect(m_player, &FramePlayer::finished, this, [this] { emit message(QStringLiteral("回放完成")); });
    updatePlaybackInfo();
    updateRecordStatus();
}

RecordWidget::~RecordWidget()
{
    m_recorder->stop();
}

// ---- 录制

bool RecordWidget::isRecording() const
{
    return m_recorder->isRecording();
}

void RecordWidget::record(const QVector<CanFrame> &frames)
{
    m_recorder->append(frames);
}

void RecordWidget::toggleRecording()
{
    if (isRecording())
        stopRecording();
    else
        startRecording();
}

bool RecordWidget::startRecording(const QString &path)
{
    QString file = path;
    if (file.isEmpty()) {
        QDir().mkpath(RecordFile::defaultDir());
        file = QDir(RecordFile::defaultDir()).filePath(RecordFile::newFileName());
    }
    QString error;
    if (!m_recorder->start(file, m_channelsInfo, &error)) {
        emit message(error);
        return false;
    }
    m_btnRecord->setText(QStringLiteral("■ 停止录制"));
    m_btnRecord->setStyleSheet(QStringLiteral("QPushButton { color: #d03030; font-weight: bold; }"));
    m_statusTimer.start();
    updateRecordStatus();
    emit recordingChanged(true);
    emit message(QStringLiteral("开始录制：%1").arg(QDir::toNativeSeparators(file)));
    return true;
}

void RecordWidget::stopRecording()
{
    if (!isRecording())
        return;
    m_recorder->stop();
    m_statusTimer.stop();
    m_btnRecord->setText(QStringLiteral("● 开始录制"));
    m_btnRecord->setStyleSheet(QString());
    updateRecordStatus();
    emit recordingChanged(false);
    emit message(QStringLiteral("录制结束：%1 帧，%2").arg(m_recorder->framesWritten())
                     .arg(QDir::toNativeSeparators(m_recorder->path())));
}

void RecordWidget::updateRecordStatus()
{
    if (m_recorder->path().isEmpty()) {
        m_lblRecord->setText(QStringLiteral("未录制。录制文件默认放在“文档\\CAN View 录制”"));
        return;
    }
    // 录制中数据先写进 WAL（-wal 文件），停止时才合并回主文件
    const QString p = m_recorder->path();
    const double mb = (QFileInfo(p).size() + QFileInfo(p + QStringLiteral("-wal")).size()) / 1048576.0;
    m_lblRecord->setText(QStringLiteral("%1  %2  %3 帧  %4 MB\n%5")
                             .arg(isRecording() ? QStringLiteral("<录制中>") : QStringLiteral("已结束"))
                             .arg(RecordFile::durationText(m_recorder->elapsedUs()))
                             .arg(m_recorder->framesWritten())
                             .arg(mb, 0, 'f', 2)
                             .arg(QDir::toNativeSeparators(m_recorder->path())));
}

// ---- 回放

void RecordWidget::setTargets(const QVector<SendTarget> &targets)
{
    const int keep = m_output->currentData().isValid() ? m_output->currentData().toInt() : -1;
    const QSignalBlocker block(m_output);
    m_output->clear();
    m_output->addItem(QStringLiteral("只显示"), -1);
    for (const SendTarget &t : targets)
        if (t.canSend)
            m_output->addItem(QStringLiteral("发送到 %1").arg(t.name), t.channel);
    m_output->setCurrentIndex(qMax(0, m_output->findData(keep)));
}

void RecordWidget::choosePlayback()
{
    const QString start = m_player->isOpen() ? QFileInfo(m_player->path()).absolutePath() : RecordFile::defaultDir();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开录制文件"), start, RecordFile::filter());
    if (!path.isEmpty())
        openPlayback(path);
}

bool RecordWidget::openPlayback(const QString &path)
{
    if (isRecording() && QFileInfo(path) == QFileInfo(m_recorder->path())) {
        emit message(QStringLiteral("这个文件正在录制，先停止录制再回放"));
        return false;
    }
    QString error;
    const bool ok = m_player->open(path, &error);
    if (!ok)
        emit message(QStringLiteral("打不开 %1：%2").arg(QDir::toNativeSeparators(path), error));
    m_player->setSpeed(m_speed->currentData().toDouble());
    m_player->setLoop(m_loop->isChecked());
    updatePlaybackInfo();
    return ok;
}

bool RecordWidget::setOutputChannel(int channel)
{
    const int i = m_output->findData(channel);
    if (i < 0)
        return false;
    m_output->setCurrentIndex(i);
    return true;
}

void RecordWidget::play()
{
    m_player->play();
}

void RecordWidget::updatePlaybackInfo()
{
    const bool open = m_player->isOpen();
    m_btnPlay->setEnabled(open);
    m_btnStop->setEnabled(open);
    m_slider->setEnabled(open);
    if (!open) {
        m_lblFile->setText(QStringLiteral("未打开"));
        return;
    }
    const FramePlayer::Info &i = m_player->info();
    QStringList chs;
    for (int c : i.channelIds)
        chs << QString::number(c);
    m_lblFile->setText(QStringLiteral("%1\n%2 帧，时长 %3，通道 %4，录制于 %5")
                           .arg(QFileInfo(m_player->path()).fileName())
                           .arg(i.frames)
                           .arg(RecordFile::durationText(i.durationUs()))
                           .arg(chs.join(QStringLiteral("、")))
                           .arg(i.created.left(19).replace(QLatin1Char('T'), QLatin1Char(' '))));
    m_lblFile->setToolTip(i.channels);
    onPosition(m_player->position());
}

void RecordWidget::onPlayerFrames(const QVector<CanFrame> &frames)
{
    const int dir = m_direction->currentIndex();
    const int out = m_output->currentData().toInt();
    QVector<CanFrame> list;
    list.reserve(frames.size());
    for (const CanFrame &f : frames) {
        if ((dir == 1 && f.tx) || (dir == 2 && !f.tx))
            continue;
        if (out >= 0 && (f.error || f.busError))   // 错误帧、发送失败的帧发不到总线上
            continue;
        list.append(f);
    }
    if (!list.isEmpty())
        emit playbackFrames(list, out);
}

void RecordWidget::onPosition(qint64 recUs)
{
    const FramePlayer::Info &i = m_player->info();
    const qint64 rel = recUs - i.firstUs;
    if (!m_sliderHeld && i.durationUs() > 0) {
        const QSignalBlocker block(m_slider);
        m_slider->setValue(int(rel * 1000 / i.durationUs()));
    }
    m_lblTime->setText(QStringLiteral("%1 / %2").arg(RecordFile::durationText(rel), RecordFile::durationText(i.durationUs())));
}
