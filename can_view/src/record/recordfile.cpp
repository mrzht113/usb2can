#include "recordfile.h"

#include <QDateTime>
#include <QDir>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

namespace RecordFile {

QString defaultDir()
{
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(docs).filePath(QStringLiteral("CAN View 录制"));
}

QString newFileName()
{
    return QStringLiteral("can_%1.%2").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")), suffix());
}

bool createSchema(QSqlDatabase &db, QString *error)
{
    const char *sql[] = {
        // WAL：录制时写入不阻塞读取；NORMAL：每次提交不强制刷盘，断电最多丢最后一批
        "PRAGMA journal_mode=WAL",
        "PRAGMA synchronous=NORMAL",
        "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT)",
        "CREATE TABLE IF NOT EXISTS frames("
        " seq INTEGER PRIMARY KEY,"
        " rec_us INTEGER NOT NULL,"
        " sys_ms INTEGER NOT NULL,"
        " channel INTEGER NOT NULL,"
        " dir INTEGER NOT NULL,"
        " can_id INTEGER NOT NULL,"
        " flags INTEGER NOT NULL,"
        " data BLOB,"
        " err INTEGER NOT NULL DEFAULT 0)",
        "CREATE INDEX IF NOT EXISTS frames_rec_us ON frames(rec_us)",
    };
    QSqlQuery q(db);
    for (const char *s : sql) {
        if (!q.exec(QString::fromLatin1(s))) {
            if (error)
                *error = q.lastError().text();
            return false;
        }
    }
    return true;
}

bool setMeta(QSqlDatabase &db, const QString &key, const QString &value)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)"));
    q.addBindValue(key);
    q.addBindValue(value);
    return q.exec();
}

QString meta(QSqlDatabase &db, const QString &key)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT value FROM meta WHERE key = ?"));
    q.addBindValue(key);
    return (q.exec() && q.next()) ? q.value(0).toString() : QString();
}

quint32 packFlags(const CanFrame &f)
{
    return (f.extended ? Ext : 0) | (f.remote ? Rtr : 0) | (f.fd ? Fd : 0) | (f.brs ? Brs : 0)
         | (f.error ? Error : 0) | (f.busError ? BusError : 0);
}

quint64 packError(const CanFrame &f)
{
    if (!f.busError)
        return 0;
    return quint64(f.errorCode) | quint64(f.errorFlags) << 8 | quint64(f.errorState) << 16 | quint64(f.tec) << 24
         | quint64(f.rec) << 32 | quint64(f.errorCount) << 40;
}

void unpack(CanFrame &f, quint32 flags, quint64 err)
{
    f.extended = flags & Ext;
    f.remote = flags & Rtr;
    f.fd = flags & Fd;
    f.brs = flags & Brs;
    f.error = flags & Error;
    f.busError = flags & BusError;
    if (f.busError) {
        f.errorCode = quint8(err);
        f.errorFlags = quint8(err >> 8);
        f.errorState = quint8(err >> 16);
        f.tec = quint8(err >> 24);
        f.rec = quint8(err >> 32);
        f.errorCount = quint32(err >> 40);
    }
}

QString durationText(qint64 us)
{
    if (us < 0)
        us = 0;
    const qint64 ms = us / 1000;
    const qint64 h = ms / 3600000;
    const QString mmss = QStringLiteral("%1:%2.%3")
                             .arg((ms / 60000) % 60, 2, 10, QLatin1Char('0'))
                             .arg((ms / 1000) % 60, 2, 10, QLatin1Char('0'))
                             .arg(ms % 1000, 3, 10, QLatin1Char('0'));
    return h ? QStringLiteral("%1:%2").arg(h).arg(mmss) : mmss;
}

} // namespace RecordFile
