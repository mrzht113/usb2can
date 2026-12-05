#pragma once

#include "canframe.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QSemaphore>
#include <QThread>
#include <QVector>
#include <QWaitCondition>
#include <atomic>

// 把收发的帧写进录制文件（SQLite）。append() 在界面线程调用，只把帧放进缓冲；
// 写库在自己的线程里，每 200 ms 一个事务，每秒几万帧也不会拖慢界面
class FrameRecorder : public QThread
{
    Q_OBJECT
public:
    explicit FrameRecorder(QObject *parent = nullptr);
    ~FrameRecorder() override;

    // 新建（覆盖）录制文件并开始录制；channels 是各通道设备与参数的说明，存进 meta
    bool start(const QString &path, const QString &channels, QString *error);
    // 写完缓冲里剩下的帧，关闭文件
    void stop();
    bool isRecording() const { return m_recording; }

    void append(const QVector<CanFrame> &frames);

    QString path() const { return m_path; }
    quint64 framesWritten() const { return m_written; }
    qint64 elapsedUs() const { return m_recording ? m_clock.nsecsElapsed() / 1000 : m_lastDurationUs; }

signals:
    // 写库出错（磁盘满等），录制已停止
    void failed(const QString &error);

protected:
    void run() override;

private:
    struct Row
    {
        qint64 recUs;
        qint64 sysMs;
        int channel;
        bool tx;
        quint32 id;
        quint32 flags;
        QByteArray data;
        quint64 err;
    };

    QString m_path;
    QString m_channels;
    QString m_conn;
    bool m_recording = false;

    // 录制时间轴：各通道设备时间戳 + 偏移 = 从开始录制算起的上位机时间
    QElapsedTimer m_clock;
    QHash<int, qint64> m_offsets;
    qint64 m_lastDurationUs = 0;

    QMutex m_mutex;
    QWaitCondition m_wake;
    QVector<Row> m_buffer;
    bool m_stop = false;

    QSemaphore m_opened;
    QString m_openError;
    std::atomic<quint64> m_written{0};
};
