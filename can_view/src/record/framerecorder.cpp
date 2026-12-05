#include "framerecorder.h"

#include "recordfile.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QSqlError>
#include <QSqlQuery>

// 设备时间戳和上位机时钟相差超过这么多，就认为设备时间重新开始了（通道重启），重新对齐
static constexpr qint64 kResyncUs = 500000;

FrameRecorder::FrameRecorder(QObject *parent)
    : QThread(parent)
{
    m_conn = QStringLiteral("canrec_writer_%1").arg(quintptr(this));
}

FrameRecorder::~FrameRecorder()
{
    stop();
}

bool FrameRecorder::start(const QString &path, const QString &channels, QString *error)
{
    stop();
    // SQLite 打开已有文件会接着写：录制总是从空文件开始
    for (const QString &f : {path, path + QStringLiteral("-wal"), path + QStringLiteral("-shm")})
        if (QFile::exists(f) && !QFile::remove(f)) {
            if (error)
                *error = QStringLiteral("无法覆盖 %1").arg(f);
            return false;
        }

    m_path = path;
    m_channels = channels;
    m_stop = false;
    m_buffer.clear();
    m_offsets.clear();
    m_written = 0;
    m_openError.clear();
    QThread::start();
    m_opened.acquire();   // 等线程建好数据库
    if (!m_openError.isEmpty()) {
        wait();
        if (error)
            *error = m_openError;
        return false;
    }
    m_clock.start();
    m_recording = true;
    return true;
}

void FrameRecorder::stop()
{
    if (isRunning()) {   // 写库出错时线程已经自己结束
        {
            QMutexLocker lock(&m_mutex);
            m_stop = true;
            m_wake.wakeAll();
        }
        wait();
    }
    if (m_recording)
        m_lastDurationUs = m_clock.nsecsElapsed() / 1000;
    m_recording = false;
}

void FrameRecorder::append(const QVector<CanFrame> &frames)
{
    if (!m_recording || frames.isEmpty())
        return;
    const qint64 hostUs = m_clock.nsecsElapsed() / 1000;
    const qint64 sysMs = QDateTime::currentMSecsSinceEpoch();

    QVector<Row> rows;
    rows.reserve(frames.size());
    for (const CanFrame &f : frames) {
        auto it = m_offsets.find(f.channel);
        qint64 rec = 0;
        if (it != m_offsets.end())
            rec = qint64(f.timestampUs) + it.value();
        if (it == m_offsets.end() || qAbs(rec - hostUs) > kResyncUs) {
            m_offsets[f.channel] = hostUs - qint64(f.timestampUs);
            rec = hostUs;
        }
        Row r;
        r.recUs = rec;
        r.sysMs = f.sysTime.isValid() ? f.sysTime.toMSecsSinceEpoch() : sysMs;
        r.channel = f.channel;
        r.tx = f.tx;
        r.id = f.id;
        r.flags = RecordFile::packFlags(f);
        r.data = f.data;
        r.err = RecordFile::packError(f);
        rows.append(r);
    }
    QMutexLocker lock(&m_mutex);
    m_buffer += rows;
}

void FrameRecorder::run()
{
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_conn);
        db.setDatabaseName(m_path);
        QString error;
        if (!db.open())
            error = db.lastError().text();
        else if (RecordFile::createSchema(db, &error)) {
            RecordFile::setMeta(db, QStringLiteral("format"), QStringLiteral("canview-rec"));
            RecordFile::setMeta(db, QStringLiteral("version"), QString::number(RecordFile::kVersion));
            RecordFile::setMeta(db, QStringLiteral("created"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
            RecordFile::setMeta(db, QStringLiteral("app"), QCoreApplication::applicationName());
            RecordFile::setMeta(db, QStringLiteral("channels"), m_channels);
        }
        m_openError = error.isEmpty() ? QString() : QStringLiteral("无法创建录制文件：%1").arg(error);
        m_opened.release();

        if (m_openError.isEmpty()) {
            QSqlQuery ins(db);
            ins.prepare(QStringLiteral("INSERT INTO frames(rec_us, sys_ms, channel, dir, can_id, flags, data, err) "
                                       "VALUES(?, ?, ?, ?, ?, ?, ?, ?)"));
            qint64 lastRec = 0;
            for (bool done = false; !done;) {
                QVector<Row> rows;
                {
                    QMutexLocker lock(&m_mutex);
                    if (!m_stop)
                        m_wake.wait(&m_mutex, 200);
                    rows.swap(m_buffer);
                    done = m_stop;
                }
                if (rows.isEmpty())
                    continue;
                db.transaction();
                for (const Row &r : std::as_const(rows)) {
                    ins.bindValue(0, r.recUs);
                    ins.bindValue(1, r.sysMs);
                    ins.bindValue(2, r.channel);
                    ins.bindValue(3, r.tx ? 1 : 0);
                    ins.bindValue(4, qint64(r.id));
                    ins.bindValue(5, qint64(r.flags));
                    ins.bindValue(6, r.data);
                    ins.bindValue(7, qint64(r.err));
                    if (!ins.exec()) {
                        error = ins.lastError().text();
                        break;
                    }
                    lastRec = qMax(lastRec, r.recUs);
                }
                if (!error.isEmpty() || !db.commit()) {
                    if (error.isEmpty())
                        error = db.lastError().text();
                    db.rollback();
                    emit failed(QStringLiteral("写录制文件失败，录制已停止：%1").arg(error));
                    break;
                }
                m_written += quint64(rows.size());
            }
            ins.finish();
            RecordFile::setMeta(db, QStringLiteral("frames"), QString::number(m_written.load()));
            RecordFile::setMeta(db, QStringLiteral("duration_us"), QString::number(lastRec));
            // 合并 WAL，录制文件就是一个完整的 .canrec，可以直接拷走
            QSqlQuery(db).exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
            QSqlQuery(db).exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(m_conn);
}
