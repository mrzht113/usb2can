#include "frameplayer.h"

#include "recordfile.h"

#include <QDateTime>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

static constexpr int kChunk = 4000;       // 一次从库里取的帧数
static constexpr int kMaxPerTick = 5000;  // 每次定时器最多输出的帧数（“尽快”时的节流）

FramePlayer::FramePlayer(QObject *parent)
    : QObject(parent)
{
    m_conn = QStringLiteral("canrec_player_%1").arg(quintptr(this));
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(5);
    connect(&m_timer, &QTimer::timeout, this, &FramePlayer::tick);
}

FramePlayer::~FramePlayer()
{
    close();
}

bool FramePlayer::open(const QString &path, QString *error)
{
    close();
    error->clear();
    if (!QFileInfo::exists(path)) {
        *error = QStringLiteral("文件不存在");
        return false;
    }
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_conn);
        db.setDatabaseName(path);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!db.open()) {
            *error = db.lastError().text();
        } else if (RecordFile::meta(db, QStringLiteral("format")) != QStringLiteral("canview-rec")) {
            *error = QStringLiteral("不是 CAN View 的录制文件");
        } else {
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("SELECT count(*), min(rec_us), max(rec_us) FROM frames")) && q.next()) {
                m_info.frames = q.value(0).toLongLong();
                m_info.firstUs = q.value(1).toLongLong();
                m_info.lastUs = q.value(2).toLongLong();
            }
            if (q.exec(QStringLiteral("SELECT DISTINCT channel FROM frames ORDER BY channel")))
                while (q.next())
                    m_info.channelIds.append(q.value(0).toInt());
            m_info.created = RecordFile::meta(db, QStringLiteral("created"));
            m_info.channels = RecordFile::meta(db, QStringLiteral("channels"));
            if (m_info.frames == 0)
                *error = QStringLiteral("文件里没有帧");
        }
        if (!error->isEmpty())
            db.close();
    }
    if (!error->isEmpty()) {
        QSqlDatabase::removeDatabase(m_conn);
        m_info = Info();
        return false;
    }
    m_path = path;
    seek(m_info.firstUs);
    return true;
}

void FramePlayer::close()
{
    pause();
    if (m_path.isEmpty())
        return;
    m_path.clear();
    m_info = Info();
    m_buf.clear();
    QSqlDatabase::database(m_conn, false).close();
    QSqlDatabase::removeDatabase(m_conn);
}

// 取下一批帧；按到达顺序（seq）输出，时间取 rec_us
bool FramePlayer::fetch()
{
    if (m_eof)
        return false;
    QSqlQuery q(QSqlDatabase::database(m_conn, false));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT seq, rec_us, channel, dir, can_id, flags, data, err FROM frames "
                             "WHERE seq > ? ORDER BY seq LIMIT %1").arg(kChunk));
    q.addBindValue(m_lastSeq);
    if (!q.exec()) {
        m_eof = true;
        return false;
    }
    // 已输出的部分丢掉，剩下的挪到前面
    m_buf.remove(0, m_bufPos);
    m_bufPos = 0;
    int n = 0;
    qint64 prev = m_buf.isEmpty() ? m_pos : qint64(m_buf.last().timestampUs);
    while (q.next()) {
        CanFrame f;
        m_lastSeq = q.value(0).toLongLong();
        // 多个通道交错时 rec_us 可能略有倒退：不让时间往回走
        prev = qMax(prev, q.value(1).toLongLong());
        f.timestampUs = quint64(prev);
        f.channel = q.value(2).toInt();
        f.tx = q.value(3).toInt() != 0;
        f.id = quint32(q.value(4).toLongLong());
        f.data = q.value(6).toByteArray();
        RecordFile::unpack(f, quint32(q.value(5).toLongLong()), quint64(q.value(7).toLongLong()));
        m_buf.append(f);
        ++n;
    }
    if (n < kChunk)
        m_eof = true;
    return n > 0;
}

void FramePlayer::restartClock()
{
    m_basePos = m_pos;
    m_clock.start();
}

void FramePlayer::play()
{
    if (!isOpen() || m_playing)
        return;
    if (m_eof && m_bufPos >= m_buf.size())   // 已经放完：从头开始
        seek(m_info.firstUs);
    m_playing = true;
    restartClock();
    m_timer.start();
    emit stateChanged(true);
}

void FramePlayer::pause()
{
    if (!m_playing)
        return;
    m_playing = false;
    m_timer.stop();
    emit stateChanged(false);
    emit positionChanged(m_pos);
}

void FramePlayer::stop()
{
    pause();
    if (isOpen())
        seek(m_info.firstUs);
}

void FramePlayer::seek(qint64 recUs)
{
    if (!isOpen())
        return;
    recUs = qBound(m_info.firstUs, recUs, m_info.lastUs);
    m_buf.clear();
    m_bufPos = 0;
    m_eof = false;
    m_lastSeq = 0;
    QSqlQuery q(QSqlDatabase::database(m_conn, false));
    q.prepare(QStringLiteral("SELECT min(seq) FROM frames WHERE rec_us >= ?"));
    q.addBindValue(recUs);
    if (q.exec() && q.next() && !q.value(0).isNull())
        m_lastSeq = q.value(0).toLongLong() - 1;
    m_pos = recUs;
    if (m_playing)
        restartClock();
    emit positionChanged(m_pos);
}

void FramePlayer::setSpeed(double speed)
{
    m_speed = speed;
    if (m_playing)
        restartClock();
}

void FramePlayer::tick()
{
    const bool fastest = m_speed <= 0;
    const qint64 target = fastest ? m_info.lastUs
                                  : m_basePos + qint64(double(m_clock.nsecsElapsed() / 1000) * m_speed);
    QVector<CanFrame> out;
    const QDateTime now = QDateTime::currentDateTime();
    while (out.size() < kMaxPerTick) {
        if (m_bufPos >= m_buf.size() && !fetch())
            break;
        if (m_bufPos >= m_buf.size())
            break;
        CanFrame &f = m_buf[m_bufPos];
        if (qint64(f.timestampUs) > target)
            break;
        f.sysTime = now;
        out.append(f);
        ++m_bufPos;
    }
    if (!out.isEmpty()) {
        m_pos = qint64(out.last().timestampUs);
        emit framesReady(out);
    }
    if (!fastest)
        m_pos = qMax(m_pos, qMin(target, m_info.lastUs));
    else if (out.size() >= kMaxPerTick)
        restartClock();

    if (m_eof && m_bufPos >= m_buf.size()) {
        if (m_loop) {
            seek(m_info.firstUs);
            restartClock();
        } else {
            m_pos = m_info.lastUs;
            pause();
            emit finished();
        }
        return;
    }
    const qint64 ms = m_clock.elapsed();
    if (ms - m_lastNotify >= 50 || ms < m_lastNotify) {
        m_lastNotify = ms;
        emit positionChanged(m_pos);
    }
}
