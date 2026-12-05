// 协议插件自测：加载 plugins/ 下的插件，用几帧已知报文核对解析结果。
// 不需要界面和硬件：plugin_test [插件目录]
//
// 退出码：0 全部通过；1 有失败。

#include "canplugin.h"
#include "pluginmanager.h"
#include "protocolconfig.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QTextStream>

#include <functional>
#include <memory>

namespace {

QTextStream &out()
{
    static QTextStream stream(stdout);
    return stream;
}

int g_failed = 0;

void check(bool ok, const QString &what, const QString &detail = QString())
{
    if (ok) {
        out() << "PASS  " << what << '\n';
    } else {
        ++g_failed;
        out() << "FAIL  " << what << (detail.isEmpty() ? QString() : QStringLiteral("  —— ") + detail) << '\n';
    }
    out().flush();
}

CanFrame frame(quint32 id, bool extended, const QByteArray &data)
{
    CanFrame f;
    f.id = id;
    f.extended = extended;
    f.data = data;
    return f;
}

QString chipsText(const DecodeResult &r)
{
    QStringList chips;
    for (const IdChip &chip : r.idChips)
        chips << chip.text;
    return chips.join(QStringLiteral(" | "));
}

void testProtocol(const QString &id, const QString &expectName, const std::function<void(ProtocolDecoder *)> &body)
{
    const PluginManager::Entry *entry = PluginManager::instance().find(id);
    check(entry != nullptr, QStringLiteral("插件 %1 已加载").arg(id));
    if (!entry)
        return;
    if (!expectName.isEmpty())
        check(entry->name == expectName, QStringLiteral("插件 %1 显示名").arg(id),
              QStringLiteral("得到 \"%1\"，期望 \"%2\"").arg(entry->name, expectName));

    std::unique_ptr<ProtocolDecoder> decoder = PluginManager::instance().createDecoder(id);
    check(bool(decoder), QStringLiteral("插件 %1 能创建解析器").arg(id));
    if (decoder)
        body(decoder.get());
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    // 用单独的应用名，别动 can_view 自己的配置
    QCoreApplication::setOrganizationName(QStringLiteral("usb2can"));
    QCoreApplication::setApplicationName(QStringLiteral("can_view_plugin_test"));

    const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                 : QCoreApplication::applicationDirPath() + QStringLiteral("/plugins");
    qputenv("CANVIEW_PLUGIN_DIR", dir.toLocal8Bit());

    const int loaded = PluginManager::instance().loadAll();
    out() << "插件目录：" << dir << "\n加载：" << loaded << " 个\n";
    for (const PluginManager::Entry &e : PluginManager::instance().entries())
        out() << "  " << e.id << "  " << e.name << "  v" << e.version << '\n';
    for (const QString &error : PluginManager::instance().errors())
        out() << "  错误：" << error << '\n';
    out().flush();

    // ---- CANopen：SDO 读请求、NMT、心跳、扩展帧应不识别
    testProtocol(QStringLiteral("canopen"), QStringLiteral("CANopen (CiA 301)"), [](ProtocolDecoder *decoder) {
        const DecodeResult sdo = decoder->decode(frame(0x601, false, QByteArray::fromHex("4000200000000000")));
        check(sdo.valid && sdo.summary == QStringLiteral("SDO 读 0x2000:00"),
              QStringLiteral("CANopen SDO 读请求"), sdo.summary);

        const DecodeResult nmt = decoder->decode(frame(0x000, false, QByteArray::fromHex("0105")));
        check(nmt.valid && nmt.summary == QStringLiteral("NMT 启动节点 → 节点 5"),
              QStringLiteral("CANopen NMT 启动节点"), nmt.summary);

        const DecodeResult hb = decoder->decode(frame(0x705, false, QByteArray::fromHex("05")));
        check(hb.valid && hb.summary == QStringLiteral("心跳 运行"), QStringLiteral("CANopen 心跳"), hb.summary);

        const DecodeResult ext = decoder->decode(frame(0x601, true, QByteArray::fromHex("40002000")));
        check(!ext.valid, QStringLiteral("CANopen 不解析扩展帧"), ext.summary);

        const DecodeResult pdo = decoder->decode(frame(0x185, false, QByteArray::fromHex("0102030405060708")));
        check(pdo.valid && pdo.summary == QStringLiteral("TPDO1 8 字节"), QStringLiteral("CANopen TPDO1"), pdo.summary);

        // 现场抓到的几帧（节点 91 = 0x5B）：0x180+0x5B = 0x1DB，0x200+0x5B = 0x25B
        const DecodeResult tpdo91 = decoder->decode(frame(0x1DB, false, QByteArray::fromHex("0040070844082207")));
        check(tpdo91.valid && tpdo91.summary == QStringLiteral("TPDO1 8 字节")
                  && chipsText(tpdo91).contains(QStringLiteral("节点 91")),
              QStringLiteral("节点 91 的 0x1DB 是 TPDO1"), tpdo91.summary);
        const DecodeResult rpdo91 = decoder->decode(frame(0x25B, false, QByteArray::fromHex("40440800")));
        check(rpdo91.valid && rpdo91.summary == QStringLiteral("RPDO1 4 字节")
                  && chipsText(rpdo91).contains(QStringLiteral("节点 91")),
              QStringLiteral("节点 91 的 0x25B 是 RPDO1"), rpdo91.summary);

        // 同一个映射对任何节点都成立：节点 1 的 RPDO1 是 0x201，节点 74(0x4A) 的是 0x24A
        const DecodeResult rpdo1 = decoder->decode(frame(0x201, false, QByteArray::fromHex("01020304")));
        check(rpdo1.valid && rpdo1.summary == QStringLiteral("RPDO1 4 字节")
                  && chipsText(rpdo1).contains(QStringLiteral("节点 1")),
              QStringLiteral("节点 1 的 0x201 是 RPDO1"), rpdo1.summary);
        const DecodeResult rpdo74 = decoder->decode(frame(0x24A, false, QByteArray::fromHex("01020304")));
        check(rpdo74.valid && rpdo74.summary == QStringLiteral("RPDO1 4 字节")
                  && chipsText(rpdo74).contains(QStringLiteral("节点 74")),
              QStringLiteral("节点 74 的 0x24A 是 RPDO1"), rpdo74.summary);

        // RPDO4 最高：0x500+节点，别和后边的 0x580 SDO 响应搞混
        const DecodeResult rpdo4 = decoder->decode(frame(0x55B, false, QByteArray::fromHex("01020304")));
        check(rpdo4.valid && rpdo4.summary == QStringLiteral("RPDO4 4 字节"),
              QStringLiteral("节点 91 的 0x55B 是 RPDO4"), rpdo4.summary);
        const DecodeResult sdoResp = decoder->decode(frame(0x5DB, false, QByteArray::fromHex("4300100092010200")));
        check(sdoResp.valid && sdoResp.summary.startsWith(QStringLiteral("SDO ")),
              QStringLiteral("0x5DB 仍是 SDO 响应，不是 RPDO"), sdoResp.summary);
    });

    // ---- Cyphal：节点 42 的 Heartbeat（主题 7509），CAN ID 0x107D552A
    testProtocol(QStringLiteral("cyphal"), QStringLiteral("Cyphal/CAN (libcanard v1+)"), [](ProtocolDecoder *decoder) {
        QByteArray data = QByteArray(7, '\0');
        data[0] = 100;              // uptime = 100 s
        data.append(char(0xC0));    // 尾字节：SOT=1 EOT=1 T=0 TID=0
        const DecodeResult r = decoder->decode(frame(0x107D552A, true, data));
        check(r.valid && r.summary == QStringLiteral("Heartbeat 运行 100s 健康:正常 模式:运行"),
              QStringLiteral("Cyphal Heartbeat"), r.summary);
        check(chipsText(r).contains(QStringLiteral("主题 7509 Heartbeat")),
              QStringLiteral("Cyphal Heartbeat 主题标签"), chipsText(r));

        const DecodeResult std = decoder->decode(frame(0x123, false, data));
        check(!std.valid, QStringLiteral("Cyphal 不解析标准帧"), std.summary);
    });

    // ---- DroneCAN：NodeStatus（类型 341），源节点 42，优先级 5
    testProtocol(QStringLiteral("dronecan"), QStringLiteral("DroneCAN/UAVCAN v0 (libcanard v0)"), [](ProtocolDecoder *decoder) {
        const quint32 id = (quint32(5) << 24) | (quint32(341) << 8) | 42;
        QByteArray data = QByteArray::fromHex("64000000" "00" "0000");
        data.append(char(0xC0));
        const DecodeResult r = decoder->decode(frame(id, true, data));
        check(r.valid && r.summary == QStringLiteral("NodeStatus 运行 100s 健康:OK 模式:运行"),
              QStringLiteral("DroneCAN NodeStatus"), r.summary);
        check(chipsText(r).contains(QStringLiteral("341 NodeStatus")),
              QStringLiteral("DroneCAN 类型标签"), chipsText(r));
    });

    // ---- J1939：EEC1（PGN 61444），转速 0x2710 * 0.125 = 1250 rpm
    testProtocol(QStringLiteral("j1939"), QStringLiteral("SAE J1939"), [](ProtocolDecoder *decoder) {
        const CanFrame f = frame(0x0CF00400, true, QByteArray::fromHex("FFFFFF1027FFFFFF"));
        const DecodeResult r = decoder->decode(f);
        check(r.valid && r.summary == QStringLiteral("EEC1 发动机转速 1250.0 rpm"),
              QStringLiteral("J1939 EEC1 转速"), r.summary);
        check(chipsText(r).contains(QStringLiteral("PGN 61444 EEC1")),
              QStringLiteral("J1939 PGN 标签"), chipsText(r));
    });

    // ---- 旧版本配置迁移：protocol/type 是数字枚举，新版本用插件 id
    {
        QSettings settings;
        settings.remove(QStringLiteral("protocol/id"));
        settings.setValue(QStringLiteral("protocol/type"), 1);
        ProtocolConfig legacy;
        legacy.load();
        check(legacy.protocol == QStringLiteral("canopen"),
              QStringLiteral("旧配置 protocol/type=1 迁移为 canopen"),
              legacy.protocol.isEmpty() ? QStringLiteral("空") : legacy.protocol);
        settings.remove(QStringLiteral("protocol/id"));
        settings.remove(QStringLiteral("protocol/type"));
    }

    out() << (g_failed == 0 ? "全部通过" : QStringLiteral("失败 %1 项").arg(g_failed)) << '\n';
    out().flush();
    return g_failed == 0 ? 0 : 1;
}
