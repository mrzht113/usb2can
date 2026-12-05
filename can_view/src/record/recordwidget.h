#pragma once

#include "canframe.h"
#include "channelselector.h"

#include <QTimer>
#include <QWidget>

class FramePlayer;
class FrameRecorder;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

// “录制 / 回放”面板：
//   录制：把所有通道收发的帧写进 .canrec（SQLite）文件
//   回放：按原来的时间间隔把录制文件里的帧放进 CAN 视图，或者从某个通道发到总线上
class RecordWidget : public QWidget
{
    Q_OBJECT
public:
    explicit RecordWidget(QWidget *parent = nullptr);
    ~RecordWidget() override;

    // 主窗口收到 / 发出的帧都交给这里；没在录制时直接忽略
    void record(const QVector<CanFrame> &frames);
    bool isRecording() const;

    // 录制时写进文件的通道说明（设备、波特率、模式）
    void setChannelsInfo(const QString &info) { m_channelsInfo = info; }
    // 回放可以发送到的通道
    void setTargets(const QVector<SendTarget> &targets);

    bool startRecording(const QString &path = QString());
    void stopRecording();
    bool openPlayback(const QString &path);
    void play();
    // 回放输出到哪个通道（-1 只显示）；通道不能发送时返回 false
    bool setOutputChannel(int channel);

signals:
    // 回放输出的帧。sendChannel < 0：只显示；否则从这个通道发到总线
    void playbackFrames(const QVector<CanFrame> &frames, int sendChannel);
    void message(const QString &text);
    void recordingChanged(bool recording);

public:
    void toggleRecording();

private:
    void updateRecordStatus();
    void choosePlayback();
    void updatePlaybackInfo();
    void onPlayerFrames(const QVector<CanFrame> &frames);
    void onPosition(qint64 recUs);

    FrameRecorder *m_recorder;
    FramePlayer *m_player;
    QString m_channelsInfo;
    QTimer m_statusTimer;

    QPushButton *m_btnRecord;
    QPushButton *m_btnRecordDir;
    QLabel *m_lblRecord;

    QPushButton *m_btnOpen;
    QLabel *m_lblFile;
    QPushButton *m_btnPlay;
    QPushButton *m_btnStop;
    QSlider *m_slider;
    QLabel *m_lblTime;
    QComboBox *m_speed;
    QCheckBox *m_loop;
    QComboBox *m_direction;   // 全部 / 只接收帧 / 只发送帧
    QComboBox *m_output;      // 只显示 / 发送到通道 N
    bool m_sliderHeld = false;
};
