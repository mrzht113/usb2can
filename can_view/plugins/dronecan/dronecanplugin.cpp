#include "dronecanplugin.h"

#include "canpluginutil.h"

namespace {

using namespace CanPluginUtil;

const QColor cBlue = Colors::Blue;
const QColor cOrange = Colors::Orange;
const QColor cGreen = Colors::Green;
const QColor cPurple = Colors::Purple;
const QColor cGray = Colors::Gray;
const QColor cTeal = Colors::Teal;
const QColor cBrown = Colors::Brown;

class DroneCanDecoder : public ProtocolDecoder
{
public:
    DecodeResult decode(const CanFrame &f) const override
    {
        DecodeResult r;
        if (!f.extended || f.data.isEmpty() || f.remote)
            return r;
        r.valid = true;

        const QByteArray &d = f.data;
        const int n = d.size();
        const quint32 id = f.id;
        const int prio = int((id >> 24) & 0x1F);
        const bool service = (id >> 7) & 1;
        const int src = int(id & 0x7F);
        const TailByte t = tailOf(d);

        r.idChips.append({QStringLiteral("P%1").arg(prio), cGray});
        QString what;
        int msgType = -1;
        if (!service) {
            if (src == 0) {
                const int disc = int((id >> 10) & 0x3FFF);
                const int low = int((id >> 8) & 0x3);
                r.idChips.append({QStringLiteral("匿名消息"), cBlue});
                r.idChips.append({QStringLiteral("类型低2位 %1").arg(low), cOrange});
                what = QStringLiteral("匿名消息 鉴别码 %1").arg(disc);
                r.details << QStringLiteral("DroneCAN 匿名消息  优先级 %1  鉴别码 %2  类型ID低2位 %3").arg(prio).arg(disc).arg(low);
            } else {
                msgType = int((id >> 8) & 0xFFFF);
                const QString tname = messageName(msgType);
                r.idChips.append({QStringLiteral("消息"), cBlue});
                r.idChips.append({QStringLiteral("类型 %1%2").arg(msgType).arg(tname.isEmpty() ? QString() : QStringLiteral(" ") + tname), cOrange});
                r.idChips.append({QStringLiteral("源 %1").arg(src), cTeal});
                what = QStringLiteral("消息 %1%2").arg(msgType).arg(tname.isEmpty() ? QString() : QStringLiteral(" ") + tname);
                r.details << QStringLiteral("DroneCAN 消息  优先级 %1  数据类型ID %2  源节点 %3").arg(prio).arg(msgType).arg(src);
            }
        } else {
            const int stype = int((id >> 16) & 0xFF);
            const bool req = (id >> 15) & 1;
            const int dst = int((id >> 8) & 0x7F);
            const QString sname = serviceName(stype);
            r.idChips.append({req ? QStringLiteral("请求") : QStringLiteral("响应"), req ? cOrange : cBrown});
            r.idChips.append({QStringLiteral("服务 %1%2").arg(stype).arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname), cPurple});
            r.idChips.append({QStringLiteral("%1→%2").arg(src).arg(dst), cTeal});
            what = QStringLiteral("%1 服务 %2%3").arg(req ? QStringLiteral("请求") : QStringLiteral("响应")).arg(stype)
                       .arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname);
            r.details << QStringLiteral("DroneCAN 服务%1  优先级 %2  服务类型ID %3  %4 → %5")
                             .arg(req ? QStringLiteral("请求") : QStringLiteral("响应")).arg(prio).arg(stype).arg(src).arg(dst);
        }

        const int payload = n - 1;
        if (msgType == 341 && t.sot && t.eot && payload >= 7) {
            static const char *health[] = {"OK", "WARNING", "ERROR", "CRITICAL"};
            static const char *mode[] = {"运行", "初始化", "维护", "软件更新", "?", "?", "?", "离线"};
            const quint8 hm = quint8(d[4]);
            addSpan(r, d, 0, 4, cGreen, QStringLiteral("运行时间(s)"));
            addSpan(r, d, 4, 1, cOrange, QStringLiteral("健康/模式/子模式"));
            addSpan(r, d, 5, 2, cGray, QStringLiteral("厂商状态码"));
            r.summary = QStringLiteral("NodeStatus 运行 %1s 健康:%2 模式:%3")
                            .arg(u32le(d, 0))
                            .arg(QString::fromLatin1(health[hm >> 6]))
                            .arg(QString::fromUtf8(mode[(hm >> 3) & 7]));
        } else {
            // 多帧传输的首帧，前两个字节是传输 CRC
            const bool crcHere = t.sot && !t.eot && payload >= 2;
            if (crcHere)
                addSpan(r, d, 0, 2, cGray, QStringLiteral("传输CRC"));
            addSpan(r, d, crcHere ? 2 : 0, crcHere ? payload - 2 : payload, cBlue, QStringLiteral("载荷"));
            r.summary = QStringLiteral("%1  %2").arg(what, tailText(t));
        }
        addSpan(r, d, n - 1, 1, cPurple, QStringLiteral("尾字节 SOT=%1 EOT=%2 T=%3 TID=%4").arg(t.sot).arg(t.eot).arg(t.toggle).arg(t.tid));
        if (t.sot && t.toggle)
            r.details << QStringLiteral("⚠ 首帧翻转位为 1：DroneCAN 首帧应为 0（Cyphal 为 1）");
        return r;
    }

private:
    static QString messageName(int t)
    {
        switch (t) {
        case 1: return QStringLiteral("dynamic_node_id.Allocation");
        case 4: return QStringLiteral("GlobalTimeSync");
        case 341: return QStringLiteral("NodeStatus");
        case 1030: return QStringLiteral("esc.RawCommand");
        case 1034: return QStringLiteral("esc.Status");
        case 16383: return QStringLiteral("debug.LogMessage");
        default: return QString();
        }
    }

    static QString serviceName(int t)
    {
        switch (t) {
        case 1: return QStringLiteral("GetNodeInfo");
        case 2: return QStringLiteral("GetDataTypeInfo");
        case 4: return QStringLiteral("GetTransportStats");
        case 5: return QStringLiteral("RestartNode");
        case 10: return QStringLiteral("param.ExecuteOpcode");
        case 11: return QStringLiteral("param.GetSet");
        default: return QString();
        }
    }
};

} // namespace

QString DroneCanPlugin::id() const
{
    return QStringLiteral("dronecan");
}

QString DroneCanPlugin::name() const
{
    return QStringLiteral("DroneCAN/UAVCAN v0 (libcanard v0)");
}

QString DroneCanPlugin::version() const
{
    return QStringLiteral("1.0");
}

QString DroneCanPlugin::description() const
{
    return QStringLiteral("DroneCAN / UAVCAN v0（libcanard v0 分支）：优先级、数据类型ID、源/目的节点、尾字节、多帧 CRC，解析 NodeStatus。只解析 29 位扩展帧。");
}

ProtocolDecoder *DroneCanPlugin::createDecoder()
{
    return new DroneCanDecoder;
}
