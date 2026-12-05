#include "otaclient.h"

#include "u2c2_proto.h"
#include "u2c2command.h"
#include "winusblink.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include <cstring>

// 与 usb2can/11/ota/ota_layout.h 一致
static const quint32 kSlotAddr = 0x08004000u;
static const quint32 kAppMagic = 0x41433255u; // "U2CA"

template<typename T>
static T fromBytes(const QByteArray &data)
{
    T value;
    std::memset(&value, 0, sizeof(T));
    std::memcpy(&value, data.constData(), size_t(qMin(int(sizeof(T)), int(data.size()))));
    return value;
}

template<typename T>
static QByteArray toBytes(const T &value)
{
    return QByteArray(reinterpret_cast<const char *>(&value), int(sizeof(T)));
}

static quint32 crc32(const QByteArray &data)
{
    quint32 crc = 0xFFFFFFFFu;
    for (char c : data) {
        crc ^= quint8(c);
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static void pump(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
}

OtaClient::OtaClient() = default;

OtaClient::~OtaClient()
{
    close();
}

QString OtaClient::stateText(int state)
{
    switch (state) {
    case U2C2_OTA_IDLE: return QStringLiteral("正常运行（已确认）");
    case U2C2_OTA_PENDING: return QStringLiteral("新固件待安装（重启后生效）");
    case U2C2_OTA_TRIAL: return QStringLiteral("新固件试运行（未确认）");
    default: return QStringLiteral("未知 %1").arg(state);
    }
}

QString OtaClient::resultText(int result)
{
    switch (result) {
    case U2C2_OTA_RES_NONE: return QStringLiteral("无");
    case U2C2_OTA_RES_INSTALLED: return QStringLiteral("升级成功");
    case U2C2_OTA_RES_ROLLED_BACK: return QStringLiteral("新固件未确认，已回滚到旧固件");
    case U2C2_OTA_RES_BAD_IMAGE: return QStringLiteral("镜像校验失败，未安装");
    default: return QStringLiteral("未知 %1").arg(result);
    }
}

bool OtaClient::loadImage(const QString &path, Image *image, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("无法打开 %1").arg(path);
        return false;
    }
    QByteArray bin;

    if (QFileInfo(path).suffix().compare(QLatin1String("hex"), Qt::CaseInsensitive) == 0) {
        // Intel HEX：只接受落在槽 A 的数据
        quint32 base = 0;
        int lineNo = 0;
        while (!file.atEnd()) {
            ++lineNo;
            const QByteArray line = file.readLine().trimmed();
            if (line.isEmpty())
                continue;
            if (!line.startsWith(':')) {
                *error = QStringLiteral("第 %1 行不是 Intel HEX 格式").arg(lineNo);
                return false;
            }
            const QByteArray rec = QByteArray::fromHex(line.mid(1));
            if (rec.size() < 5 || rec.size() != 5 + quint8(rec[0])) {
                *error = QStringLiteral("第 %1 行长度错误").arg(lineNo);
                return false;
            }
            quint8 sum = 0;
            for (char c : rec)
                sum = quint8(sum + quint8(c));
            if (sum != 0) {
                *error = QStringLiteral("第 %1 行校验和错误").arg(lineNo);
                return false;
            }
            const int len = quint8(rec[0]);
            const quint32 off = (quint32(quint8(rec[1])) << 8) | quint8(rec[2]);
            switch (quint8(rec[3])) {
            case 0x00: {
                const quint32 addr = base + off;
                if (addr < kSlotAddr) {
                    *error = QStringLiteral("HEX 中有 0x%1 的数据：这是 bootloader 或完整镜像，请选择 app.hex").arg(addr, 8, 16, QLatin1Char('0'));
                    return false;
                }
                const int pos = int(addr - kSlotAddr);
                if (bin.size() < pos + len)
                    bin.append(QByteArray(pos + len - bin.size(), char(0xFF)));
                std::memcpy(bin.data() + pos, rec.constData() + 4, size_t(len));
                break;
            }
            case 0x02: base = ((quint32(quint8(rec[4])) << 8) | quint8(rec[5])) << 4; break;
            case 0x04: base = ((quint32(quint8(rec[4])) << 8) | quint8(rec[5])) << 16; break;
            default: break; // 01 结束、03/05 入口地址
            }
        }
    } else {
        bin = file.readAll();
    }

    if (bin.size() < 8) {
        *error = QStringLiteral("镜像为空");
        return false;
    }

    // 向量表：初始栈在 RAM，复位入口在槽 A 内
    const quint32 sp = fromBytes<quint32>(bin);
    const quint32 pc = fromBytes<quint32>(bin.mid(4));
    if (sp < 0x20000000u || sp > 0x20010000u || !(pc & 1u) || pc < kSlotAddr || pc >= kSlotAddr + quint32(bin.size())) {
        *error = QStringLiteral("不是链接在 0x%1 的应用镜像（复位入口 0x%2）").arg(kSlotAddr, 8, 16, QLatin1Char('0')).arg(pc, 8, 16, QLatin1Char('0'));
        return false;
    }

    image->data = bin;
    image->crc32 = crc32(bin);
    image->version = 0;
    image->name.clear();
    image->build.clear();
    for (int i = 0; i + 56 <= qMin(int(bin.size()), 2048); i += 4) {
        if (fromBytes<quint32>(bin.mid(i)) == kAppMagic) {
            image->version = fromBytes<quint32>(bin.mid(i + 4));
            image->name = QString::fromLatin1(bin.mid(i + 8, 24)).section(QChar(0), 0, 0);
            image->build = QString::fromLatin1(bin.mid(i + 32, 24)).section(QChar(0), 0, 0);
            break;
        }
    }
    return true;
}

bool OtaClient::open(const QString &serial, QString *error)
{
    close();
    for (const WinUsbLink::DeviceEntry &e : WinUsbLink::enumerate(QStringLiteral(U2C2_INTERFACE_GUID))) {
        if (!serial.isEmpty() && e.serial.compare(serial, Qt::CaseInsensitive) != 0)
            continue;
        m_link = std::make_unique<WinUsbLink>();
        if (!m_link->open(e.path, U2C2_EP_IN, U2C2_EP_OUT, error)) {
            m_link.reset();
            return false;
        }
        m_serial = e.serial;
        return true;
    }
    *error = serial.isEmpty() ? QStringLiteral("没有找到 U2C v2 设备") : QStringLiteral("没有找到序列号为 %1 的设备").arg(serial);
    return false;
}

void OtaClient::close()
{
    if (m_link)
        m_link->close();
    m_link.reset();
}

bool OtaClient::readState(DeviceState *st, QString *error)
{
    if (!m_link)
        return false;
    QByteArray r;
    if (!m_link->controlIn(U2C2_REQ_GET_INFO, 0, &r, int(sizeof(u2c2_info_t)), error))
        return false;
    const u2c2_info_t info = fromBytes<u2c2_info_t>(r);
    *st = DeviceState();
    st->serial = m_serial;
    st->fwVersion = info.fw_version;
    st->otaSupported = info.features & U2C_FEAT_OTA;
    if (!st->otaSupported)
        return true;

    if (!m_link->controlIn(U2C2_REQ_OTA_INFO, 0, &r, int(sizeof(u2c2_ota_info_t)), error))
        return false;
    const u2c2_ota_info_t ota = fromBytes<u2c2_ota_info_t>(r);
    st->state = ota.state;
    st->result = ota.result;
    st->attempts = ota.attempts;
    st->bootloaderVersion = ota.bootloader_version;
    st->slotSize = ota.slot_size;
    st->writeUnit = qMax(1u, ota.write_unit);
    st->maxChunk = ota.max_chunk;
    st->storedVersion = ota.stored_version;
    return true;
}

bool OtaClient::upload(const Image &image, const Progress &progress, QString *error)
{
    DeviceState st;
    if (!readState(&st, error))
        return false;
    if (!st.otaSupported || st.bootloaderVersion == 0) {
        *error = QStringLiteral("设备固件不支持 OTA，或没有烧录 bootloader");
        return false;
    }
    if (quint32(image.data.size()) > st.slotSize) {
        *error = QStringLiteral("镜像 %1 字节，超过设备升级区 %2 字节").arg(image.data.size()).arg(st.slotSize);
        return false;
    }
    if (st.state == U2C2_OTA_TRIAL) {
        *error = QStringLiteral("设备正在试运行新固件，请先确认后再升级");
        return false;
    }

    u2c2_ota_begin_t begin{};
    begin.size = quint32(image.data.size());
    begin.crc32 = image.crc32;
    begin.version = image.version;
    progress(0, QStringLiteral("擦除设备下载区…"));
    if (!u2c2Command(*m_link, U2C2_REQ_OTA_BEGIN, toBytes(begin), error, 10000)) {
        *error = QStringLiteral("开始升级失败：%1").arg(*error);
        return false;
    }

    // 按写入单元补齐，最后一块用 0xFF 填充（CRC 只算原始长度）
    const int unit = int(st.writeUnit);
    const int chunk = int(st.maxChunk / st.writeUnit * st.writeUnit);
    QByteArray padded = image.data;
    if (padded.size() % unit)
        padded.append(QByteArray(unit - padded.size() % unit, char(0xFF)));

    QElapsedTimer timer;
    timer.start();
    for (int off = 0; off < padded.size(); off += chunk) {
        u2c2_ota_write_t hdr{};
        hdr.offset = quint32(off);
        const QByteArray payload = toBytes(hdr) + padded.mid(off, chunk);
        if (!u2c2Command(*m_link, U2C2_REQ_OTA_WRITE, payload, error, 2000)) {
            *error = QStringLiteral("写入偏移 %1 失败：%2").arg(off).arg(*error);
            return false;
        }
        const int done = qMin(off + chunk, int(padded.size()));
        const double sec = timer.elapsed() / 1000.0;
        progress(5 + done * 85 / int(padded.size()),
                 QStringLiteral("写入 %1 / %2 字节  %3 KB/s").arg(done).arg(padded.size())
                     .arg(sec > 0 ? done / 1024.0 / sec : 0.0, 0, 'f', 1));
    }

    progress(92, QStringLiteral("设备校验镜像…"));
    if (!u2c2Command(*m_link, U2C2_REQ_OTA_FINISH, QByteArray(), error, 5000)) {
        *error = QStringLiteral("设备校验镜像失败：%1").arg(*error);
        return false;
    }
    return true;
}

bool OtaClient::reboot(QString *error)
{
    if (!m_link)
        return false;
    // 设备回复结果后约 200 ms 复位；复位过程中轮询可能失败，不算错误
    QString ignore;
    const bool ok = u2c2Command(*m_link, U2C2_REQ_REBOOT, QByteArray(), &ignore, 1000);
    Q_UNUSED(ok);
    Q_UNUSED(error);
    close();
    return true;
}

bool OtaClient::confirm(QString *error)
{
    return m_link && u2c2Command(*m_link, U2C2_REQ_OTA_CONFIRM, QByteArray(), error, 3000);
}

bool OtaClient::waitForDevice(const QString &serial, int timeoutMs, QString *error)
{
    QElapsedTimer t;
    t.start();
    pump(500); // 等旧设备从系统中消失
    while (t.elapsed() < timeoutMs) {
        QString e;
        if (open(serial, &e)) {
            DeviceState st;
            if (readState(&st, &e))
                return true;
            close();
        }
        pump(300);
    }
    *error = QStringLiteral("%1 秒内设备没有重新连接").arg(timeoutMs / 1000);
    return false;
}

bool OtaClient::update(const Image &image, const Progress &progress, QString *error)
{
    const QString serial = m_serial;
    if (!upload(image, progress, error))
        return false;

    progress(94, QStringLiteral("重启设备，bootloader 安装新固件…"));
    reboot(error);
    if (!waitForDevice(serial, 20000, error))
        return false;

    DeviceState st;
    if (!readState(&st, error))
        return false;
    if (st.state == U2C2_OTA_TRIAL) {
        progress(97, QStringLiteral("新固件 %1 已启动，确认…").arg(versionText(st.fwVersion)));
        if (!confirm(error))
            return false;
        readState(&st, error);
    }
    if (st.result != U2C2_OTA_RES_INSTALLED || (image.version && st.fwVersion != image.version)) {
        *error = QStringLiteral("升级未生效：当前 %1，%2").arg(versionText(st.fwVersion), resultText(st.result));
        return false;
    }
    progress(100, QStringLiteral("升级完成，当前固件 %1").arg(versionText(st.fwVersion)));
    return true;
}
