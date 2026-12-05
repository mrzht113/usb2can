#include "canopen_ota.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include <cstring>

namespace {

quint32 crc32(const QByteArray &data)
{
    quint32 crc = 0xFFFFFFFFu;
    for (char ch : data) {
        crc ^= quint8(ch);
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

quint32 u32le(const QByteArray &d)
{
    return quint32(quint8(d[0])) | (quint32(quint8(d[1])) << 8)
         | (quint32(quint8(d[2])) << 16) | (quint32(quint8(d[3])) << 24);
}

QString cleanString(const QByteArray &d)
{
    const int nul = d.indexOf('\0');
    return QString::fromLatin1(nul >= 0 ? d.left(nul) : d).trimmed();
}

// GD32 从站：app 起始 0x08008000，最大 96 KB；栈在 0x20000000..0x20008000
constexpr quint32 kAppBase = 0x08008000u;
constexpr quint32 kAppMax = 0x00018000u;
constexpr quint32 kRamBase = 0x20000000u;
constexpr quint32 kRamMax = 0x20008000u;

} // namespace

CanOpenOta::CanOpenOta(SdoClient *sdo, NmtSender nmt)
    : m_sdo(sdo)
    , m_nmt(std::move(nmt))
{
}

void CanOpenOta::pump(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool CanOpenOta::readU32(quint16 index, quint8 sub, quint32 *value, QString *error)
{
    QByteArray d;
    if (!m_sdo->read(index, sub, &d, error))
        return false;
    while (d.size() < 4)
        d.append('\0');
    *value = u32le(d);
    return true;
}

bool CanOpenOta::readString(quint16 index, quint8 sub, QString *value, QString *error)
{
    QByteArray d;
    if (!m_sdo->read(index, sub, &d, error))
        return false;
    *value = cleanString(d);
    return true;
}

bool CanOpenOta::readInfo(CanOpenInfo *info, QString *error)
{
    *info = CanOpenInfo();
    info->node = m_sdo->node();

    QString ignored;
    QString *err = &ignored;
    QByteArray d;

    if (m_sdo->read(0x1008, 0, &d, err)) {
        info->deviceName = cleanString(d);
        info->valid = true;
    }
    if (m_sdo->read(0x1000, 0, &d, err) && d.size() >= 4) {
        while (d.size() < 4)
            d.append('\0');
        info->deviceType = u32le(d);
    }
    if (m_sdo->read(0x100A, 0, &d, err))
        info->swVersion = cleanString(d);
    if (m_sdo->read(0x1018, 1, &d, err) && d.size() >= 4) {
        while (d.size() < 4)
            d.append('\0');
        info->vendorId = u32le(d);
    }
    QByteArray id;
    if (m_sdo->read(0x1018, 2, &id, err) && id.size() >= 4)
        info->productCode = u32le(id);
    if (m_sdo->read(0x1018, 3, &id, err) && id.size() >= 4)
        info->revision = u32le(id);
    if (m_sdo->read(0x1018, 4, &id, err) && id.size() >= 4)
        info->serial = u32le(id);

    if (m_sdo->read(0x1F56, 1, &id, err) && id.size() >= 4) {
        info->storedCrc = u32le(id);
        info->hasOtaObjects = true;
    }
    if (m_sdo->read(0x1F57, 1, &id, err) && id.size() >= 4) {
        info->otaStatus = u32le(id);
        info->hasOtaObjects = true;
    }

    if (!info->valid) {
        *error = QStringLiteral("节点 %1 没有响应 0x1008（不是 CANopen 节点，或不在总线上）").arg(m_sdo->node());
        return false;
    }
    return true;
}

bool CanOpenOta::waitForName(const QString &part, int timeoutMs, CanOpenInfo *info, QString *error)
{
    QElapsedTimer timer;
    timer.start();
    QString lastError;
    while (timer.elapsed() < timeoutMs) {
        m_sdo->setTimeoutMs(300);   // 重启期间用短超时快速轮询
        CanOpenInfo current;
        QString e;
        if (readInfo(&current, &e)) {
            if (info)
                *info = current;
            if (current.deviceName.contains(part, Qt::CaseInsensitive)) {
                m_sdo->setTimeoutMs(1500);
                return true;
            }
            lastError = QStringLiteral("当前设备名 \"%1\" 不含 \"%2\"").arg(current.deviceName, part);
        } else {
            lastError = e;
        }
        pump(150);
    }
    m_sdo->setTimeoutMs(1500);
    *error = QStringLiteral("%1 秒内没有等到设备名包含 \"%2\" 的节点：%3")
                 .arg(timeoutMs / 1000)
                 .arg(part, lastError);
    return false;
}

bool CanOpenOta::update(const CanOpenUpdateParams &params, const Progress &progress, QString *error)
{
    m_muted.clear();
    if (params.node < 1 || params.node > 127) {
        *error = QStringLiteral("节点号无效");
        return false;
    }
    if (params.image.size() < 8) {
        *error = QStringLiteral("镜像为空");
        return false;
    }
    m_sdo->setNode(params.node);
    m_sdo->setTimeoutMs(1500);

    // 1. 先让主站/其他节点安静（NMT 预运行或停止）；记录下来，结束/失败后恢复
    for (int node : params.muteNodes) {
        if (node < 1 || node > 127)
            continue;
        if (progress)
            progress(0, QStringLiteral("NMT %1 节点 %2…")
                            .arg(params.muteStop ? QStringLiteral("停止") : QStringLiteral("预运行"))
                            .arg(node));
        if (!m_nmt(params.muteStop ? quint8(0x02) : quint8(0x80), node)) {
            *error = QStringLiteral("发送 NMT 给节点 %1 失败").arg(node);
            return false;
        }
        m_muted.append(node);
    }
    if (!m_muted.isEmpty() && params.quietMs > 0) {
        if (progress)
            progress(1, QStringLiteral("等待总线安静 %1 ms…").arg(params.quietMs));
        pump(params.quietMs);
    }

    // 2. 看当前是谁：app 还是已经在 bootloader
    CanOpenInfo info;
    QString readError;
    if (!readInfo(&info, &readError)) {
        *error = readError;
        return false;
    }
    if (progress)
        progress(2, QStringLiteral("目标：%1  固件 %2").arg(info.deviceName, info.swVersion));

    const bool inBootloader = info.deviceName.contains(QStringLiteral("_BL"), Qt::CaseInsensitive);
    if (!inBootloader) {
        if (progress)
            progress(3, QStringLiteral("请求进入 bootloader…"));
        QString writeError;
        if (!m_sdo->write(0x1F51, 1, QByteArray(1, char(0x00)), &writeError)) {
            *error = QStringLiteral("节点 %1 拒绝进入 bootloader：%2\n（Release 版才能升级；Debug 版没有 bootloader）")
                         .arg(params.node)
                         .arg(writeError);
            return false;
        }
        CanOpenInfo bl;
        QString waitError;
        if (!waitForName(QStringLiteral("_BL"), 6000, &bl, &waitError)) {
            *error = waitError;
            return false;
        }
        if (progress)
            progress(5, QStringLiteral("bootloader 就绪：%1").arg(bl.deviceName));
    }

    // 进 bootloader 后先发 0x1F51=3（Clear）重新擦除 app 区。
    // 这样上一次没传完（状态 IN_PROGRESS / Flash 错误）时也能重来：否则 bootloader 仍记着
    // “已擦除”，直接写会报 0x06060000（Flash 编程失败）。镜像的向量表我们在本地已经校验过。
    {
        if (progress)
            progress(5, QStringLiteral("擦除 app 区…"));
        QString clearError;
        if (!m_sdo->write(0x1F51, 1, QByteArray(1, char(0x03)), &clearError)) {
            *error = QStringLiteral("擦除失败：%1").arg(clearError);
            return false;
        }
        pump(80);
    }

    // 3. 下载镜像（分段 SDO 写 0x1F50:01）
    if (progress)
        progress(6, QStringLiteral("下载 %1（%2 字节，CRC32 %3）…")
                        .arg(params.imageName.isEmpty() ? QStringLiteral("固件") : params.imageName)
                        .arg(params.image.size())
                        .arg(params.imageCrc, 8, 16, QLatin1Char('0')));
    auto onSegment = [&](int sent, int total) {
        if (!progress)
            return;
        progress(6 + sent * 84 / qMax(1, total),
                 QStringLiteral("写入 %1 / %2 字节").arg(sent).arg(total));
    };
    QString writeError;
    if (!m_sdo->write(0x1F50, 1, params.image, &writeError, onSegment)) {
        *error = QStringLiteral("下载失败：%1").arg(writeError);
        return false;
    }

    // 4. 读回 CRC 与状态
    if (progress)
        progress(92, QStringLiteral("校验镜像 CRC…"));
    // 分段下载刚结束，SDO 服务器要等下一次 process 才回到 idle；立即发新请求会被回“命令字无效”
    pump(80);
    quint32 stored = 0;
    QString checkError;
    if (!readU32(0x1F56, 1, &stored, &checkError)) {
        pump(200);
        checkError.clear();
        if (!readU32(0x1F56, 1, &stored, &checkError)) {
            *error = QStringLiteral("读 0x1F56 失败：%1").arg(checkError);
            return false;
        }
    }
    if (params.imageCrc != 0 && stored != params.imageCrc) {
        *error = QStringLiteral("CRC 不一致：设备 0x%1，镜像 0x%2")
                     .arg(stored, 8, 16, QLatin1Char('0'))
                     .arg(params.imageCrc, 8, 16, QLatin1Char('0'));
        return false;
    }
    quint32 status = 0;
    if (readU32(0x1F57, 1, &status, &checkError)) {
        if (progress)
            progress(93, QStringLiteral("bootloader 状态：%1").arg(statusText(status)));
        if (status != 0) {
            *error = QStringLiteral("bootloader 报告错误：%1").arg(statusText(status));
            return false;
        }
    }

    // 5. 启动新固件
    if (progress)
        progress(95, QStringLiteral("启动新固件…"));
    pump(50);
    if (!m_sdo->write(0x1F51, 1, QByteArray(1, char(0x01)), &writeError)) {
        *error = QStringLiteral("启动失败：%1").arg(writeError);
        return false;
    }

    CanOpenInfo app;
    QString bootError;
    if (!waitForName(QStringLiteral("CANOPEN_IO"), 8000, &app, &bootError)) {
        *error = QStringLiteral("新固件没有起来：%1").arg(bootError);
        return false;
    }
    if (progress)
        progress(100, QStringLiteral("升级完成：%1  %2").arg(app.deviceName, app.swVersion));
    return true;
}

bool CanOpenOta::restore(QString *error)
{
    bool ok = true;
    for (int node : m_muted) {
        if (!m_nmt(0x01, node)) {
            *error = QStringLiteral("恢复节点 %1 失败（NMT Start）").arg(node);
            ok = false;
        }
    }
    m_muted.clear();
    return ok;
}

bool CanOpenOta::loadImage(const QString &path, QByteArray *data, quint32 *crc32Out, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("无法打开 %1").arg(path);
        return false;
    }
    const QByteArray bin = file.readAll();
    if (bin.size() < 8) {
        *error = QStringLiteral("镜像为空");
        return false;
    }
    if (quint32(bin.size()) > kAppMax) {
        *error = QStringLiteral("镜像 %1 字节，超过 %2 字节上限").arg(bin.size()).arg(kAppMax);
        return false;
    }

    const quint32 sp = u32le(bin.mid(0, 4));
    const quint32 pc = u32le(bin.mid(4, 4));
    if (sp < kRamBase || sp > kRamMax || !(pc & 1u) || pc < kAppBase
        || pc >= kAppBase + quint32(bin.size())) {
        *error = QStringLiteral("不是链接在 0x%1 的 Release app.bin（SP 0x%2，复位入口 0x%3）")
                     .arg(kAppBase, 8, 16, QLatin1Char('0'))
                     .arg(sp, 8, 16, QLatin1Char('0'))
                     .arg(pc, 8, 16, QLatin1Char('0'));
        return false;
    }
    *data = bin;
    *crc32Out = crc32(bin);
    return true;
}

QString CanOpenOta::statusText(quint32 status)
{
    switch (status) {
    case 0: return QStringLiteral("就绪/成功");
    case 1: return QStringLiteral("正在接收");
    case 2: return QStringLiteral("没有有效固件");
    case 3: return QStringLiteral("向量表非法（不是 0x08008000 的 Release 固件）");
    case 4: return QStringLiteral("超过 96 KB 上限");
    case 5: return QStringLiteral("Flash 擦除/编程失败");
    case 6: return QStringLiteral("整包 CRC 校验失败");
    case 7: return QStringLiteral("不支持 OTA（Debug 固件）");
    default: return QStringLiteral("未知状态 %1").arg(status);
    }
}
