#pragma once

#include "canframe.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVector>

// 回放录制文件：按录制时的时间间隔（可以加速 / 减速）依次输出帧。
// 一次从数据库取几千帧，文件再大也不会整个读进内存
class FramePlayer : public QObject
{
    Q_OBJECT
public:
    struct Info
    {
        qint64 frames = 0;
        qint64 firstUs = 0;     // 第一帧的录制时间
        qint64 lastUs = 0;
        QString created;
        QString channels;       // 录制时各通道的设备与参数
        QList<int> channelIds;  // 文件里出现的通道号
        qint64 durationUs() const { return lastUs - firstUs; }
    };

    explicit FramePlayer(QObject *parent = nullptr);
    ~FramePlayer() override;

    bool open(const QString &path, QString *error);
    void close();
    bool isOpen() const { return !m_path.isEmpty(); }
    QString path() const { return m_path; }
    const Info &info() const { return m_info; }

    void play();
    void pause();
    void stop();                 // 回到开头
    void seek(qint64 recUs);     // 跳到录制时间 recUs
    bool isPlaying() const { return m_playing; }
    qint64 position() const { return m_pos; }

    void setSpeed(double speed); // 1 = 原速；0 = 尽快
    double speed() const { return m_speed; }
    void setLoop(bool loop) { m_loop = loop; }

signals:
    // 到时间的帧：timestampUs 是录制时间（从开始录制算起），sysTime 是现在
    void framesReady(const QVector<CanFrame> &frames);
    void positionChanged(qint64 recUs);
    void stateChanged(bool playing);
    void finished();   // 放完（不循环时）

private:
    bool fetch();
    void tick();
    void restartClock();

    QString m_path;
    QString m_conn;
    Info m_info;

    QVector<CanFrame> m_buf;
    int m_bufPos = 0;
    qint64 m_lastSeq = 0;     // 已取到的最后一行
    bool m_eof = false;

    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_basePos = 0;     // 开始计时时的录制时间
    qint64 m_pos = 0;
    double m_speed = 1.0;
    bool m_loop = false;
    bool m_playing = false;
    qint64 m_lastNotify = 0;
};
