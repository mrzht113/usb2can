#include "busconfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>

// ---------------------------------------------------------------------------
// 工具
// ---------------------------------------------------------------------------

namespace BusUtil {

bool parseHex(const QString &text, QByteArray *out)
{
    QString s = text;
    s.remove(QRegularExpression(QStringLiteral("[\\s,]|0[xX]")));
    if (s.size() % 2 != 0 || s.contains(QRegularExpression(QStringLiteral("[^0-9A-Fa-f]"))))
        return false;
    *out = QByteArray::fromHex(s.toLatin1());
    return true;
}

QString toHex(const QByteArray &data)
{
    return QString::fromLatin1(data.toHex(' ').toUpper());
}

quint16 crc16Modbus(const QByteArray &data)
{
    quint16 crc = 0xFFFF;
    for (char c : data) {
        crc ^= quint8(c);
        for (int i = 0; i < 8; ++i)
            crc = (crc & 1) ? quint16((crc >> 1) ^ 0xA001) : quint16(crc >> 1);
    }
    return crc;
}

quint16 crc16Ccitt(const QByteArray &data)
{
    quint16 crc = 0xFFFF;
    for (char c : data) {
        crc ^= quint16(quint8(c) << 8);
        for (int i = 0; i < 8; ++i)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

quint32 crc32(const QByteArray &data)
{
    quint32 crc = 0xFFFFFFFFu;
    for (char c : data) {
        crc ^= quint8(c);
        for (int i = 0; i < 8; ++i)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

int checksumSize(const QString &kind)
{
    if (kind == QLatin1String("sum8") || kind == QLatin1String("xor8"))
        return 1;
    if (kind == QLatin1String("crc16modbus") || kind == QLatin1String("crc16ccitt"))
        return 2;
    if (kind == QLatin1String("crc32"))
        return 4;
    return 0;
}

static QByteArray packUint(quint32 v, int size, bool bigEndian)
{
    QByteArray b(size, '\0');
    for (int i = 0; i < size; ++i) {
        const int shift = 8 * (bigEndian ? size - 1 - i : i);
        b[i] = char((v >> shift) & 0xFF);
    }
    return b;
}

static quint32 unpackUint(const QByteArray &b, bool bigEndian)
{
    quint32 v = 0;
    for (int i = 0; i < b.size(); ++i) {
        const int shift = 8 * (bigEndian ? b.size() - 1 - i : i);
        v |= quint32(quint8(b[i])) << shift;
    }
    return v;
}

QByteArray checksum(const QString &kind, const QByteArray &data, bool bigEndian)
{
    if (kind == QLatin1String("sum8")) {
        quint8 s = 0;
        for (char c : data)
            s = quint8(s + quint8(c));
        return QByteArray(1, char(s));
    }
    if (kind == QLatin1String("xor8")) {
        quint8 x = 0;
        for (char c : data)
            x ^= quint8(c);
        return QByteArray(1, char(x));
    }
    if (kind == QLatin1String("crc16modbus"))
        return packUint(crc16Modbus(data), 2, bigEndian);
    if (kind == QLatin1String("crc16ccitt"))
        return packUint(crc16Ccitt(data), 2, bigEndian);
    if (kind == QLatin1String("crc32"))
        return packUint(crc32(data), 4, bigEndian);
    return QByteArray();
}

QString modbusFunctionName(int fc)
{
    switch (fc) {
    case 1: return QStringLiteral("01 读线圈");
    case 2: return QStringLiteral("02 读离散输入");
    case 3: return QStringLiteral("03 读保持寄存器");
    case 4: return QStringLiteral("04 读输入寄存器");
    case 5: return QStringLiteral("05 写单个线圈");
    case 6: return QStringLiteral("06 写单个寄存器");
    case 15: return QStringLiteral("15 写多个线圈");
    case 16: return QStringLiteral("16 写多个寄存器");
    default: return QStringLiteral("%1").arg(fc, 2, 10, QLatin1Char('0'));
    }
}

QByteArray modbusRequest(const ModbusPoll &p)
{
    QByteArray f;
    f.append(char(p.slave));
    f.append(char(p.function));
    f.append(char(p.address >> 8));
    f.append(char(p.address & 0xFF));
    switch (p.function) {
    case 5: // 写单线圈：FF00 = ON（示例值）
        f.append(char(0xFF));
        f.append(char(0x00));
        break;
    case 6: // 写单寄存器：示例值 0
        f.append('\0');
        f.append('\0');
        break;
    case 15: {
        const int bytes = (p.count + 7) / 8;
        f.append(char(p.count >> 8));
        f.append(char(p.count & 0xFF));
        f.append(char(bytes));
        f.append(QByteArray(bytes, '\0'));
        break;
    }
    case 16:
        f.append(char(p.count >> 8));
        f.append(char(p.count & 0xFF));
        f.append(char(p.count * 2));
        f.append(QByteArray(p.count * 2, '\0'));
        break;
    default: // 01 02 03 04：数量
        f.append(char(p.count >> 8));
        f.append(char(p.count & 0xFF));
        break;
    }
    const quint16 crc = crc16Modbus(f);
    f.append(char(crc & 0xFF)); // Modbus CRC 低字节在前
    f.append(char(crc >> 8));
    return f;
}

bool buildCustomFrame(const Rs485Config &c, const QByteArray &payload, QByteArray *frame, QString *error)
{
    QByteArray head, tail;
    if (!parseHex(c.header, &head) || !parseHex(c.trailer, &tail)) {
        *error = QStringLiteral("帧头或帧尾不是有效的十六进制");
        return false;
    }
    const int ck = checksumSize(c.checksum);
    QByteArray f = head;
    if (c.hasLength) {
        const int total = head.size() + c.lengthSize + payload.size() + ck + tail.size();
        const int value = (c.lengthCovers == QLatin1String("all") ? total : payload.size()) + c.lengthAdjust;
        if (value < 0 || value >= (1 << (8 * c.lengthSize))) {
            *error = QStringLiteral("长度 %1 超出 %2 字节长度字段的范围").arg(value).arg(c.lengthSize);
            return false;
        }
        f.append(packUint(quint32(value), c.lengthSize, c.lengthBigEndian));
    }
    f.append(payload);
    if (ck) {
        const int from = c.checkRange == QLatin1String("all") ? 0 : head.size();
        f.append(checksum(c.checksum, f.mid(from), c.checkBigEndian));
    }
    f.append(tail);
    *frame = f;
    return true;
}

QString parseCustomFrame(const Rs485Config &c, const QByteArray &bytes)
{
    QByteArray head, tail;
    if (!parseHex(c.header, &head) || !parseHex(c.trailer, &tail))
        return QStringLiteral("帧头或帧尾配置错误");
    const int start = head.isEmpty() ? 0 : bytes.indexOf(head);
    if (start < 0)
        return QStringLiteral("没有找到帧头 %1").arg(toHex(head));
    const QByteArray f = bytes.mid(start);
    const int ck = checksumSize(c.checksum);
    int pos = head.size();
    int dataLen = -1;

    if (c.hasLength) {
        if (f.size() < pos + c.lengthSize)
            return QStringLiteral("数据不完整：缺少长度字段");
        const int value = int(unpackUint(f.mid(pos, c.lengthSize), c.lengthBigEndian)) - c.lengthAdjust;
        pos += c.lengthSize;
        dataLen = c.lengthCovers == QLatin1String("all") ? value - (head.size() + c.lengthSize + ck + tail.size()) : value;
        if (dataLen < 0)
            return QStringLiteral("长度字段 %1 不合理").arg(value + c.lengthAdjust);
    } else if (!tail.isEmpty()) {
        const int end = f.indexOf(tail, pos);
        if (end < 0)
            return QStringLiteral("没有找到帧尾 %1").arg(toHex(tail));
        dataLen = end - pos - ck;
    } else {
        dataLen = f.size() - pos - ck;
    }
    const int frameLen = pos + dataLen + ck + tail.size();
    if (dataLen < 0 || f.size() < frameLen)
        return QStringLiteral("数据不完整：需要 %1 字节，只有 %2 字节").arg(frameLen).arg(f.size());
    if (frameLen > c.maxFrame)
        return QStringLiteral("帧长 %1 超过最大帧长 %2").arg(frameLen).arg(c.maxFrame);

    const QByteArray data = f.mid(pos, dataLen);
    QStringList out;
    if (start > 0)
        out << QStringLiteral("跳过帧头前 %1 字节").arg(start);
    out << QStringLiteral("数据 (%1 字节): %2").arg(dataLen).arg(toHex(data));
    if (ck) {
        const int from = c.checkRange == QLatin1String("all") ? 0 : head.size();
        const QByteArray expect = checksum(c.checksum, f.mid(from, pos + dataLen - from), c.checkBigEndian);
        const QByteArray got = f.mid(pos + dataLen, ck);
        out << (expect == got ? QStringLiteral("校验正确 %1").arg(toHex(got))
                              : QStringLiteral("校验错误：收到 %1，应为 %2").arg(toHex(got), toHex(expect)));
    }
    if (!tail.isEmpty() && f.mid(pos + dataLen + ck, tail.size()) != tail)
        out << QStringLiteral("帧尾不匹配：收到 %1").arg(toHex(f.mid(pos + dataLen + ck, tail.size())));
    if (f.size() > frameLen)
        out << QStringLiteral("帧后还有 %1 字节（下一帧）").arg(f.size() - frameLen);
    return out.join(QLatin1Char('\n'));
}

QStringList validate(const Rs485Config &c)
{
    QStringList e;
    if (c.baud < 300 || c.baud > 10000000)
        e << QStringLiteral("RS485 波特率应在 300 ~ 10000000 之间");
    if (c.deLeadUs < 0 || c.deLagUs < 0 || c.deLeadUs > 10000 || c.deLagUs > 10000)
        e << QStringLiteral("DE 切换延时应在 0 ~ 10000 µs 之间");
    QByteArray tmp;
    if (c.mode == QLatin1String("raw") && c.split == QLatin1String("delimiter") && (!parseHex(c.delimiter, &tmp) || tmp.isEmpty()))
        e << QStringLiteral("原始收发：结束符不是有效的十六进制");
    if (c.mode == QLatin1String("modbus")) {
        if (c.modbusRole == QLatin1String("slave") && (c.localAddress < 1 || c.localAddress > 247))
            e << QStringLiteral("Modbus 从站地址应在 1 ~ 247 之间");
        for (int i = 0; i < c.polls.size(); ++i) {
            const ModbusPoll &p = c.polls[i];
            const QString who = QStringLiteral("轮询第 %1 行").arg(i + 1);
            if (p.slave < 1 || p.slave > 247)
                e << who + QStringLiteral("：从站地址应在 1 ~ 247 之间");
            const bool bits = p.function == 1 || p.function == 2 || p.function == 15;
            const int maxCount = bits ? 2000 : (p.function == 16 ? 123 : 125);
            if ((p.function != 5 && p.function != 6) && (p.count < 1 || p.count > maxCount))
                e << who + QStringLiteral("：数量应在 1 ~ %1 之间").arg(maxCount);
            if (p.address < 0 || p.address > 65535 || p.address + qMax(1, p.count) - 1 > 65535)
                e << who + QStringLiteral("：地址超出 0 ~ 65535");
            if (p.periodMs < 10)
                e << who + QStringLiteral("：周期不能小于 10 ms");
            const bool wide = p.type == QLatin1String("UINT32") || p.type == QLatin1String("INT32") || p.type == QLatin1String("FLOAT32");
            if (wide && !bits && p.count % 2 != 0)
                e << who + QStringLiteral("：32 位数据类型需要偶数个寄存器");
        }
    }
    if (c.mode == QLatin1String("custom")) {
        if (!parseHex(c.header, &tmp) || !parseHex(c.trailer, &tmp))
            e << QStringLiteral("私有协议：帧头或帧尾不是有效的十六进制");
        if (c.header.trimmed().isEmpty() && c.trailer.trimmed().isEmpty() && !c.hasLength)
            e << QStringLiteral("私有协议：帧头、帧尾、长度字段至少要有一个，否则无法分帧");
        if (c.maxFrame < 4 || c.maxFrame > 4096)
            e << QStringLiteral("私有协议：最大帧长应在 4 ~ 4096 之间");
    }
    return e;
}

QStringList validate(const EtherCatConfig &c)
{
    QStringList e;
    if (c.cycleUs < 62 || c.cycleUs > 100000)
        e << QStringLiteral("EtherCAT 主站周期应在 62 ~ 100000 µs 之间");
    if (c.dcEnabled && qAbs(c.dcShiftUs) >= c.cycleUs)
        e << QStringLiteral("DC 同步偏移必须小于周期");
    QVector<int> positions;
    for (const EcSlave &s : c.slaves) {
        if (positions.contains(s.position))
            e << QStringLiteral("从站位置 %1 重复").arg(s.position);
        positions.append(s.position);
    }
    if (c.stationAlias < 0 || c.stationAlias > 0xFFFF)
        e << QStringLiteral("站别名应在 0 ~ 65535 之间");
    if (c.syncMode == QLatin1String("DC") && (c.sync0CycleUs < 62 || c.sync0CycleUs > 100000))
        e << QStringLiteral("SYNC0 周期应在 62 ~ 100000 µs 之间");
    auto overlap = [](int a, int alen, int b, int blen) { return a < b + blen && b < a + alen; };
    struct Area { QString name; int start; int len; };
    const QVector<Area> areas = {
        {QStringLiteral("SM0 邮箱输出"), c.mbxOutStart, c.mbxOutSize},
        {QStringLiteral("SM1 邮箱输入"), c.mbxInStart, c.mbxInSize},
        {QStringLiteral("SM2 过程数据输出"), c.outputsStart, qMax(1, c.outputBytes())},
        {QStringLiteral("SM3 过程数据输入"), c.inputsStart, qMax(1, c.inputBytes())},
    };
    for (int i = 0; i < areas.size(); ++i) {
        if (areas[i].start < 0x1000 || areas[i].start + areas[i].len > 0x10000)
            e << QStringLiteral("%1 超出 ESC 过程数据 RAM（0x1000 ~ 0xFFFF）").arg(areas[i].name);
        for (int j = i + 1; j < areas.size(); ++j)
            if (overlap(areas[i].start, areas[i].len, areas[j].start, areas[j].len))
                e << QStringLiteral("%1 与 %2 地址重叠").arg(areas[i].name, areas[j].name);
    }
    for (int i = 0; i < c.pdo.size(); ++i)
        if (c.pdo[i].bits < 1 || c.pdo[i].bits > 64)
            e << QStringLiteral("PDO 第 %1 行：位长应在 1 ~ 64 之间").arg(i + 1);
    return e;
}

} // namespace BusUtil

// ---------------------------------------------------------------------------
// 序列化
// ---------------------------------------------------------------------------

int EtherCatConfig::outputBytes() const
{
    int bits = 0;
    for (const EcPdoEntry &p : pdo)
        if (p.output)
            bits += p.bits;
    return (bits + 7) / 8;
}

int EtherCatConfig::inputBytes() const
{
    int bits = 0;
    for (const EcPdoEntry &p : pdo)
        if (!p.output)
            bits += p.bits;
    return (bits + 7) / 8;
}

static QString hex32(quint32 v)
{
    return QStringLiteral("0x%1").arg(v, 8, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x"));
}

static quint32 fromHex32(const QJsonValue &v, quint32 def)
{
    bool ok = false;
    const quint32 x = v.toString().toUInt(&ok, 0);
    return ok ? x : def;
}

QJsonObject BusConfig::toJson() const
{
    const Rs485Config &r = rs485;
    QJsonArray polls;
    for (const ModbusPoll &p : r.polls)
        polls.append(QJsonObject{{"enabled", p.enabled}, {"name", p.name}, {"slave", p.slave}, {"function", p.function},
                                 {"address", p.address}, {"count", p.count}, {"type", p.type}, {"order", p.order},
                                 {"periodMs", p.periodMs}});
    const QJsonObject rs{
        {"channel", r.channel}, {"baud", r.baud}, {"dataBits", r.dataBits}, {"parity", r.parity}, {"stopBits", r.stopBits},
        {"termination", r.termination}, {"deLeadUs", r.deLeadUs}, {"deLagUs", r.deLagUs}, {"mode", r.mode},
        {"display", r.display}, {"split", r.split}, {"splitTimeoutMs", r.splitTimeoutMs}, {"splitLength", r.splitLength},
        {"delimiter", r.delimiter}, {"modbusRole", r.modbusRole}, {"localAddress", r.localAddress},
        {"responseTimeoutMs", r.responseTimeoutMs}, {"retries", r.retries}, {"frameGapMs", r.frameGapMs}, {"polls", polls},
        {"header", r.header}, {"trailer", r.trailer}, {"hasLength", r.hasLength}, {"lengthSize", r.lengthSize},
        {"lengthBigEndian", r.lengthBigEndian}, {"lengthCovers", r.lengthCovers}, {"lengthAdjust", r.lengthAdjust},
        {"checksum", r.checksum}, {"checkRange", r.checkRange}, {"checkBigEndian", r.checkBigEndian}, {"maxFrame", r.maxFrame}};

    const EtherCatConfig &e = ethercat;
    QJsonArray slaves;
    for (const EcSlave &s : e.slaves)
        slaves.append(QJsonObject{{"position", s.position}, {"name", s.name}, {"vendorId", hex32(s.vendorId)},
                                  {"productCode", hex32(s.productCode)}, {"alias", s.alias}, {"state", s.state}});
    QJsonArray pdo;
    for (const EcPdoEntry &p : e.pdo)
        pdo.append(QJsonObject{{"output", p.output}, {"index", QStringLiteral("0x%1").arg(p.index, 4, 16, QLatin1Char('0'))},
                               {"subIndex", p.subIndex}, {"bits", p.bits}, {"name", p.name}});
    const QJsonObject ec{
        {"adapter", e.adapter}, {"cycleUs", e.cycleUs}, {"dcEnabled", e.dcEnabled}, {"dcShiftUs", e.dcShiftUs},
        {"targetState", e.targetState}, {"stateTimeoutMs", e.stateTimeoutMs}, {"watchdogMs", e.watchdogMs}, {"slaves", slaves},
        {"stationAlias", e.stationAlias}, {"vendorId", hex32(e.vendorId)}, {"productCode", hex32(e.productCode)},
        {"revision", hex32(e.revision)}, {"serial", hex32(e.serial)}, {"deviceName", e.deviceName}, {"syncMode", e.syncMode},
        {"sync0CycleUs", e.sync0CycleUs}, {"mbxOutStart", e.mbxOutStart}, {"mbxOutSize", e.mbxOutSize},
        {"mbxInStart", e.mbxInStart}, {"mbxInSize", e.mbxInSize}, {"outputsStart", e.outputsStart},
        {"inputsStart", e.inputsStart}, {"pdo", pdo}};

    return QJsonObject{{"format", "usb2can-bus-config"}, {"version", 1}, {"rs485", rs}, {"ethercat", ec}};
}

BusConfig BusConfig::fromJson(const QJsonObject &o)
{
    BusConfig c = defaults();
    const QJsonObject rs = o.value("rs485").toObject();
    Rs485Config &r = c.rs485;
    const Rs485Config d;
    r.channel = rs.value("channel").toInt(d.channel);
    r.baud = rs.value("baud").toInt(d.baud);
    r.dataBits = rs.value("dataBits").toInt(d.dataBits);
    r.parity = rs.value("parity").toString(d.parity);
    r.stopBits = rs.value("stopBits").toInt(d.stopBits);
    r.termination = rs.value("termination").toBool(d.termination);
    r.deLeadUs = rs.value("deLeadUs").toInt(d.deLeadUs);
    r.deLagUs = rs.value("deLagUs").toInt(d.deLagUs);
    r.mode = rs.value("mode").toString(d.mode);
    r.display = rs.value("display").toString(d.display);
    r.split = rs.value("split").toString(d.split);
    r.splitTimeoutMs = rs.value("splitTimeoutMs").toInt(d.splitTimeoutMs);
    r.splitLength = rs.value("splitLength").toInt(d.splitLength);
    r.delimiter = rs.value("delimiter").toString(d.delimiter);
    r.modbusRole = rs.value("modbusRole").toString(d.modbusRole);
    r.localAddress = rs.value("localAddress").toInt(d.localAddress);
    r.responseTimeoutMs = rs.value("responseTimeoutMs").toInt(d.responseTimeoutMs);
    r.retries = rs.value("retries").toInt(d.retries);
    r.frameGapMs = rs.value("frameGapMs").toInt(d.frameGapMs);
    if (rs.contains("polls")) {
        r.polls.clear();
        for (const QJsonValue &v : rs.value("polls").toArray()) {
            const QJsonObject p = v.toObject();
            ModbusPoll m;
            m.enabled = p.value("enabled").toBool(true);
            m.name = p.value("name").toString();
            m.slave = p.value("slave").toInt(1);
            m.function = p.value("function").toInt(3);
            m.address = p.value("address").toInt(0);
            m.count = p.value("count").toInt(1);
            m.type = p.value("type").toString(m.type);
            m.order = p.value("order").toString(m.order);
            m.periodMs = p.value("periodMs").toInt(1000);
            r.polls.append(m);
        }
    }
    r.header = rs.value("header").toString(d.header);
    r.trailer = rs.value("trailer").toString(d.trailer);
    r.hasLength = rs.value("hasLength").toBool(d.hasLength);
    r.lengthSize = rs.value("lengthSize").toInt(d.lengthSize);
    r.lengthBigEndian = rs.value("lengthBigEndian").toBool(d.lengthBigEndian);
    r.lengthCovers = rs.value("lengthCovers").toString(d.lengthCovers);
    r.lengthAdjust = rs.value("lengthAdjust").toInt(d.lengthAdjust);
    r.checksum = rs.value("checksum").toString(d.checksum);
    r.checkRange = rs.value("checkRange").toString(d.checkRange);
    r.checkBigEndian = rs.value("checkBigEndian").toBool(d.checkBigEndian);
    r.maxFrame = rs.value("maxFrame").toInt(d.maxFrame);

    const QJsonObject ec = o.value("ethercat").toObject();
    EtherCatConfig &e = c.ethercat;
    const EtherCatConfig de;
    e.adapter = ec.value("adapter").toString(de.adapter);
    e.cycleUs = ec.value("cycleUs").toInt(de.cycleUs);
    e.dcEnabled = ec.value("dcEnabled").toBool(de.dcEnabled);
    e.dcShiftUs = ec.value("dcShiftUs").toInt(de.dcShiftUs);
    e.targetState = ec.value("targetState").toString(de.targetState);
    e.stateTimeoutMs = ec.value("stateTimeoutMs").toInt(de.stateTimeoutMs);
    e.watchdogMs = ec.value("watchdogMs").toInt(de.watchdogMs);
    if (ec.contains("slaves")) {
        e.slaves.clear();
        for (const QJsonValue &v : ec.value("slaves").toArray()) {
            const QJsonObject s = v.toObject();
            EcSlave x;
            x.position = s.value("position").toInt();
            x.name = s.value("name").toString();
            x.vendorId = fromHex32(s.value("vendorId"), 0);
            x.productCode = fromHex32(s.value("productCode"), 0);
            x.alias = s.value("alias").toInt();
            x.state = s.value("state").toString(x.state);
            e.slaves.append(x);
        }
    }
    e.stationAlias = ec.value("stationAlias").toInt(de.stationAlias);
    e.vendorId = fromHex32(ec.value("vendorId"), de.vendorId);
    e.productCode = fromHex32(ec.value("productCode"), de.productCode);
    e.revision = fromHex32(ec.value("revision"), de.revision);
    e.serial = fromHex32(ec.value("serial"), de.serial);
    e.deviceName = ec.value("deviceName").toString(de.deviceName);
    e.syncMode = ec.value("syncMode").toString(de.syncMode);
    e.sync0CycleUs = ec.value("sync0CycleUs").toInt(de.sync0CycleUs);
    e.mbxOutStart = ec.value("mbxOutStart").toInt(de.mbxOutStart);
    e.mbxOutSize = ec.value("mbxOutSize").toInt(de.mbxOutSize);
    e.mbxInStart = ec.value("mbxInStart").toInt(de.mbxInStart);
    e.mbxInSize = ec.value("mbxInSize").toInt(de.mbxInSize);
    e.outputsStart = ec.value("outputsStart").toInt(de.outputsStart);
    e.inputsStart = ec.value("inputsStart").toInt(de.inputsStart);
    if (ec.contains("pdo")) {
        e.pdo.clear();
        for (const QJsonValue &v : ec.value("pdo").toArray()) {
            const QJsonObject p = v.toObject();
            EcPdoEntry x;
            x.output = p.value("output").toBool(true);
            x.index = quint16(fromHex32(p.value("index"), 0x7000));
            x.subIndex = quint8(p.value("subIndex").toInt(1));
            x.bits = p.value("bits").toInt(16);
            x.name = p.value("name").toString();
            e.pdo.append(x);
        }
    }
    return c;
}

BusConfig BusConfig::defaults()
{
    BusConfig c;
    ModbusPoll p;
    p.name = QStringLiteral("温度");
    p.slave = 1;
    p.function = 3;
    p.address = 0;
    p.count = 2;
    p.type = QStringLiteral("FLOAT32");
    c.rs485.polls.append(p);

    c.ethercat.pdo = {
        {true, 0x7000, 1, 16, QStringLiteral("控制字")},
        {true, 0x7000, 2, 32, QStringLiteral("目标位置")},
        {false, 0x6000, 1, 16, QStringLiteral("状态字")},
        {false, 0x6000, 2, 32, QStringLiteral("实际位置")},
    };
    return c;
}

void BusConfig::load()
{
    const QByteArray json = QSettings().value(QStringLiteral("bus/config")).toByteArray();
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    *this = doc.isObject() ? fromJson(doc.object()) : defaults();
}

void BusConfig::save() const
{
    QSettings().setValue(QStringLiteral("bus/config"), QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
}
