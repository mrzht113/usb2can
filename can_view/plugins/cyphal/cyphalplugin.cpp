#include "cyphalplugin.h"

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

QString cyphalPriority(int p)
{
    static const char *names[] = {"Exceptional", "Immediate", "Fast", "High", "Nominal", "Low", "Slow", "Optional"};
    return QString::fromLatin1(names[p & 7]);
}

class CyphalDecoder : public ProtocolDecoder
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
        const int prio = int((id >> 26) & 7);
        const bool service = (id >> 25) & 1;
        const int src = int(id & 0x7F);
        const TailByte t = tailOf(d);

        r.idChips.append({QStringLiteral("P%1").arg(prio), cGray});
        QString what;
        if (!service) {
            const bool anon = (id >> 24) & 1;
            const int subject = int((id >> 8) & 0x1FFF);
            const QString sname = subjectName(subject);
            r.idChips.append({QStringLiteral("消息"), cBlue});
            r.idChips.append({QStringLiteral("主题 %1%2").arg(subject).arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname), cOrange});
            r.idChips.append({anon ? QStringLiteral("匿名") : QStringLiteral("源 %1").arg(src), cTeal});
            what = QStringLiteral("主题 %1%2").arg(subject).arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname);
            r.details << QStringLiteral("Cyphal 消息  优先级 %1(%2)  主题ID %3  %4")
                             .arg(prio).arg(cyphalPriority(prio)).arg(subject)
                             .arg(anon ? QStringLiteral("匿名") : QStringLiteral("源节点 %1").arg(src));
            if ((id >> 23) & 1 || (id >> 7) & 1)
                r.details << QStringLiteral("⚠ 保留位不为 0，可能不是 Cyphal 帧");
        } else {
            const bool req = (id >> 24) & 1;
            const int sid = int((id >> 14) & 0x1FF);
            const int dst = int((id >> 7) & 0x7F);
            const QString sname = serviceName(sid);
            r.idChips.append({req ? QStringLiteral("请求") : QStringLiteral("响应"), req ? cOrange : cBrown});
            r.idChips.append({QStringLiteral("服务 %1%2").arg(sid).arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname), cPurple});
            r.idChips.append({QStringLiteral("%1→%2").arg(src).arg(dst), cTeal});
            what = QStringLiteral("%1 服务 %2%3").arg(req ? QStringLiteral("请求") : QStringLiteral("响应")).arg(sid)
                       .arg(sname.isEmpty() ? QString() : QStringLiteral(" ") + sname);
            r.details << QStringLiteral("Cyphal 服务%1  优先级 %2(%3)  服务ID %4  %5 → %6")
                             .arg(req ? QStringLiteral("请求") : QStringLiteral("响应"))
                             .arg(prio).arg(cyphalPriority(prio)).arg(sid).arg(src).arg(dst);
        }

        const int payload = n - 1;
        bool heartbeat = !service && ((id >> 8) & 0x1FFF) == 7509 && t.sot && t.eot && payload >= 7;
        if (heartbeat) {
            static const char *health[] = {"正常", "建议", "注意", "警告"};
            static const char *mode[] = {"运行", "初始化", "维护", "软件更新", "?", "?", "?", "?"};
            addSpan(r, d, 0, 4, cGreen, QStringLiteral("运行时间(s)"));
            addSpan(r, d, 4, 1, cOrange, QStringLiteral("健康"));
            addSpan(r, d, 5, 1, cBlue, QStringLiteral("模式"));
            addSpan(r, d, 6, 1, cGray, QStringLiteral("厂商状态"));
            r.summary = QStringLiteral("Heartbeat 运行 %1s 健康:%2 模式:%3")
                            .arg(u32le(d, 0))
                            .arg(QString::fromUtf8(health[quint8(d[4]) & 3]))
                            .arg(QString::fromUtf8(mode[quint8(d[5]) & 7]));
        } else {
            // 经典 CAN 的多帧传输，CRC-16 在最后一帧尾字节之前
            const bool crcHere = t.eot && !t.sot && !f.fd && payload >= 2;
            addSpan(r, d, 0, crcHere ? payload - 2 : payload, cBlue, QStringLiteral("载荷"));
            if (crcHere)
                addSpan(r, d, payload - 2, 2, cGray, QStringLiteral("传输CRC"));
            r.summary = QStringLiteral("%1  %2").arg(what, tailText(t));
        }
        addSpan(r, d, n - 1, 1, cPurple, QStringLiteral("尾字节 SOT=%1 EOT=%2 T=%3 TID=%4").arg(t.sot).arg(t.eot).arg(t.toggle).arg(t.tid));
        if (t.sot && !t.toggle)
            r.details << QStringLiteral("⚠ 首帧翻转位为 0：Cyphal 首帧应为 1（DroneCAN 为 0）");
        return r;
    }

private:
    static QString subjectName(int s)
    {
        switch (s) {
        case 7509: return QStringLiteral("Heartbeat");
        case 7510: return QStringLiteral("port.List");
        case 8184: return QStringLiteral("diagnostic.Record");
        default: return QString();
        }
    }

    static QString serviceName(int s)
    {
        switch (s) {
        case 384: return QStringLiteral("register.Access");
        case 385: return QStringLiteral("register.List");
        case 405: return QStringLiteral("file.Modify");
        case 406: return QStringLiteral("file.GetInfo");
        case 407: return QStringLiteral("file.List");
        case 408: return QStringLiteral("file.Read");
        case 409: return QStringLiteral("file.Write");
        case 430: return QStringLiteral("GetInfo");
        case 434: return QStringLiteral("GetTransportStatistics");
        case 435: return QStringLiteral("ExecuteCommand");
        default: return QString();
        }
    }
};

} // namespace

QString CyphalPlugin::id() const
{
    return QStringLiteral("cyphal");
}

QString CyphalPlugin::name() const
{
    return QStringLiteral("Cyphal/CAN (libcanard v1+)");
}

QString CyphalPlugin::version() const
{
    return QStringLiteral("1.0");
}

QString CyphalPlugin::description() const
{
    return QStringLiteral("Cyphal/CAN（UAVCAN v1，libcanard v1 及以后）：优先级、消息主题/服务ID、源/目的节点、尾字节，解析 Heartbeat。只解析 29 位扩展帧。");
}

ProtocolDecoder *CyphalPlugin::createDecoder()
{
    return new CyphalDecoder;
}
