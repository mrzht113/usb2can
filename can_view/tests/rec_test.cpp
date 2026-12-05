// 录制 / 回放自测：rec_test [临时目录]
//   1. 录 3 个通道共 20000 帧（含扩展帧、FD、远程帧、错误帧），检查文件里的帧数
//   2. “尽快”回放，逐帧比对内容和顺序
//   3. 1 倍速回放 50 帧（间隔 8 ms），检查总用时
//   4. 跳到中间回放，检查从哪一帧开始
#include "frameplayer.h"
#include "framerecorder.h"
#include "recordfile.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <cstdio>

static int g_failed = 0;
static void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", what.toUtf8().constData());
    if (!ok)
        ++g_failed;
}

static CanFrame makeFrame(int i)
{
    CanFrame f;
    f.channel = i % 3;
    f.id = (i % 5 == 0) ? (0x18FF0000u | quint32(i & 0xFF)) : quint32(0x100 + i % 0x600);
    f.extended = i % 5 == 0;
    f.fd = i % 7 == 0;
    f.brs = f.fd && i % 2;
    f.remote = !f.fd && i % 11 == 0;
    f.tx = i % 4 == 0;
    const int len = f.fd ? 12 : (f.remote ? 0 : i % 9);
    for (int k = 0; k < len; ++k)
        f.data.append(char((i + k) & 0xFF));
    if (i % 97 == 0) {
        f.data.clear();
        f.error = f.busError = true;
        f.errorCode = 3;
        f.errorFlags = 0x09;
        f.errorState = 3;
        f.tec = 128;
        f.rec = 7;
        f.errorCount = quint32(i);
    }
    f.timestampUs = quint64(1000000 + i * 10);   // 设备时间戳：间隔 10 us
    return f;
}

static bool same(const CanFrame &a, const CanFrame &b)
{
    return a.channel == b.channel && a.id == b.id && a.extended == b.extended && a.fd == b.fd && a.brs == b.brs
        && a.remote == b.remote && a.tx == b.tx && a.data == b.data && a.error == b.error && a.busError == b.busError
        && a.errorCode == b.errorCode && a.errorFlags == b.errorFlags && a.errorState == b.errorState && a.tec == b.tec
        && a.rec == b.rec && a.errorCount == b.errorCount;
}

// 回放到结束，返回收到的帧和用时
static QVector<CanFrame> playAll(FramePlayer &p, qint64 *elapsedMs = nullptr)
{
    QVector<CanFrame> got;
    QEventLoop loop;
    auto c1 = QObject::connect(&p, &FramePlayer::framesReady, [&](const QVector<CanFrame> &f) { got += f; });
    auto c2 = QObject::connect(&p, &FramePlayer::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    QElapsedTimer t;
    t.start();
    p.play();
    loop.exec();
    if (elapsedMs)
        *elapsedMs = t.elapsed();
    QObject::disconnect(c1);
    QObject::disconnect(c2);
    return got;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QDir::tempPath();
    const QString bulk = QDir(dir).filePath(QStringLiteral("rec_test_bulk.canrec"));
    const QString timed = QDir(dir).filePath(QStringLiteral("rec_test_timed.canrec"));
    QString error;

    // 1. 录制
    const int N = 20000;
    QVector<CanFrame> sent;
    {
        FrameRecorder rec;
        check(rec.start(bulk, QStringLiteral("测试通道"), &error), QStringLiteral("开始录制 %1").arg(error));
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < N; i += 500) {
            QVector<CanFrame> batch;
            for (int k = i; k < i + 500; ++k)
                batch.append(makeFrame(k));
            sent += batch;
            rec.append(batch);
        }
        rec.stop();
        check(rec.framesWritten() == quint64(N), QStringLiteral("写入 %1 帧（期望 %2），用时 %3 ms").arg(rec.framesWritten()).arg(N).arg(t.elapsed()));
    }

    // 2. 尽快回放
    FramePlayer player;
    check(player.open(bulk, &error), QStringLiteral("打开录制文件 %1").arg(error));
    check(player.info().frames == N, QStringLiteral("文件信息：%1 帧，通道数 %2，时长 %3")
                                         .arg(player.info().frames).arg(player.info().channelIds.size())
                                         .arg(RecordFile::durationText(player.info().durationUs())));
    player.setSpeed(0);
    qint64 ms = 0;
    QVector<CanFrame> got = playAll(player, &ms);
    int mismatch = -1;
    for (int i = 0; i < qMin(got.size(), sent.size()); ++i)
        if (!same(got[i], sent[i])) {
            mismatch = i;
            break;
        }
    check(got.size() == N && mismatch < 0, QStringLiteral("尽快回放 %1 帧，用时 %2 ms，第一处不一致：%3").arg(got.size()).arg(ms).arg(mismatch));
    bool monotonic = true;
    for (int i = 1; i < got.size(); ++i)
        monotonic = monotonic && got[i].timestampUs >= got[i - 1].timestampUs;
    check(monotonic, QStringLiteral("回放时间不倒退"));

    // 4. 跳到中间
    const qint64 mid = player.info().firstUs + player.info().durationUs() / 2;
    player.seek(mid);
    got = playAll(player);
    check(!got.isEmpty() && qint64(got.first().timestampUs) >= mid && got.size() < N && got.size() > N / 3,
          QStringLiteral("从中间回放：%1 帧，第一帧时间 %2 us（起点 %3 us）").arg(got.size()).arg(got.isEmpty() ? 0 : got.first().timestampUs).arg(mid));
    player.close();

    // 3. 1 倍速：50 帧，间隔 8 ms（共 392 ms）
    {
        FrameRecorder rec;
        rec.start(timed, QString(), &error);
        QVector<CanFrame> batch;
        for (int i = 0; i < 50; ++i) {
            CanFrame f = makeFrame(i + 1);
            f.timestampUs = quint64(5000000 + i * 8000);
            batch.append(f);
        }
        rec.append(batch);
        rec.stop();
    }
    check(player.open(timed, &error), QStringLiteral("打开第二个文件 %1").arg(error));
    player.setSpeed(1.0);
    got = playAll(player, &ms);
    check(got.size() == 50 && ms >= 370 && ms <= 520, QStringLiteral("1 倍速回放 50 帧用时 %1 ms（期望约 392 ms）").arg(ms));
    player.setSpeed(2.0);
    got = playAll(player, &ms);
    check(got.size() == 50 && ms >= 170 && ms <= 300, QStringLiteral("2 倍速回放用时 %1 ms（期望约 196 ms）").arg(ms));
    player.close();

    std::printf("%s\n", g_failed ? "有失败项" : "全部通过");
    return g_failed ? 1 : 0;
}
