#include "j1939plugin.h"

#include "canpluginutil.h"

#include <QHash>

namespace {

using namespace CanPluginUtil;

const QColor cBlue = Colors::Blue;
const QColor cOrange = Colors::Orange;
const QColor cGreen = Colors::Green;
const QColor cPurple = Colors::Purple;
const QColor cRed = Colors::Red;
const QColor cGray = Colors::Gray;
const QColor cTeal = Colors::Teal;
const QColor cBrown = Colors::Brown;

class J1939Decoder : public ProtocolDecoder
{
public:
    DecodeResult decode(const CanFrame &f) const override
    {
        DecodeResult r;
        if (!f.extended)
            return r;
        r.valid = true;

        const QByteArray &d = f.data;
        const int n = d.size();
        const quint32 id = f.id;
        const int prio = int((id >> 26) & 7);
        const quint32 edp = (id >> 25) & 1;
        const quint32 dp = (id >> 24) & 1;
        const quint32 pf = (id >> 16) & 0xFF;
        const quint32 ps = (id >> 8) & 0xFF;
        const quint32 sa = id & 0xFF;
        const bool pdu1 = pf < 240;
        const quint32 pgn = (edp << 17) | (dp << 16) | (pf << 8) | (pdu1 ? 0 : ps);
        const QString pname = pgnName(pgn);

        r.idChips.append({QStringLiteral("P%1").arg(prio), cGray});
        r.idChips.append({QStringLiteral("PGN %1%2").arg(pgn).arg(pname.isEmpty() ? QString() : QStringLiteral(" ") + pname), cOrange});
        r.idChips.append({QStringLiteral("SA %1").arg(hex(sa, 2)), cTeal});
        if (pdu1)
            r.idChips.append({QStringLiteral("DA %1").arg(ps == 0xFF ? QStringLiteral("全局") : hex(ps, 2)), cBrown});
        r.details << QStringLiteral("J1939  优先级 %1  PGN %2 (%3)  %4  源地址 %5%6")
                         .arg(prio).arg(pgn).arg(hex(pgn, 5))
                         .arg(pdu1 ? QStringLiteral("PDU1") : QStringLiteral("PDU2"))
                         .arg(hex(sa, 2))
                         .arg(pdu1 ? QStringLiteral("  目的地址 %1").arg(hex(ps, 2)) : QString());

        switch (pgn) {
        case 61444: { // EEC1
            addSpan(r, d, 3, 2, cGreen, QStringLiteral("发动机转速"));
            r.summary = QStringLiteral("EEC1 发动机转速 %1 rpm").arg(u16le(d, 3) * 0.125, 0, 'f', 1);
            break;
        }
        case 65265: { // CCVS
            addSpan(r, d, 1, 2, cGreen, QStringLiteral("车速"));
            r.summary = QStringLiteral("CCVS 车速 %1 km/h").arg(u16le(d, 1) / 256.0, 0, 'f', 2);
            break;
        }
        case 65262: { // ET1
            addSpan(r, d, 0, 1, cGreen, QStringLiteral("冷却液温度"));
            r.summary = QStringLiteral("ET1 冷却液温度 %1 °C").arg(n > 0 ? int(quint8(d[0])) - 40 : 0);
            break;
        }
        case 59904: { // Request
            addSpan(r, d, 0, 3, cOrange, QStringLiteral("请求的PGN"));
            const quint32 req = u16le(d, 0) | (n > 2 ? quint32(quint8(d[2])) << 16 : 0);
            r.summary = QStringLiteral("请求 PGN %1 %2").arg(req).arg(pgnName(req));
            break;
        }
        case 60928: // Address Claimed
            addSpan(r, d, 0, 8, cPurple, QStringLiteral("NAME"));
            r.summary = QStringLiteral("地址声明 SA %1").arg(hex(sa, 2));
            break;
        case 60416: { // TP.CM
            static const QHash<int, QString> ctrl = {
                {16, QStringLiteral("RTS")}, {17, QStringLiteral("CTS")}, {19, QStringLiteral("EndOfMsgAck")},
                {32, QStringLiteral("BAM")}, {255, QStringLiteral("Abort")}};
            const int c = n > 0 ? quint8(d[0]) : -1;
            addSpan(r, d, 0, 1, cPurple, QStringLiteral("控制字"));
            addSpan(r, d, 1, 2, cBlue, QStringLiteral("消息长度"));
            addSpan(r, d, 3, 1, cBlue, QStringLiteral("包数"));
            addSpan(r, d, 5, 3, cOrange, QStringLiteral("目标PGN"));
            const quint32 target = u16le(d, 5) | (n > 7 ? quint32(quint8(d[7])) << 16 : 0);
            r.summary = QStringLiteral("TP.CM %1 PGN %2 共 %3 字节 %4 包")
                            .arg(ctrl.value(c, hex(c, 2))).arg(target).arg(u16le(d, 1)).arg(n > 3 ? quint8(d[3]) : 0);
            break;
        }
        case 60160: // TP.DT
            addSpan(r, d, 0, 1, cPurple, QStringLiteral("序号"));
            addSpan(r, d, 1, 7, cBlue, QStringLiteral("数据"));
            r.summary = QStringLiteral("TP.DT 第 %1 包").arg(n > 0 ? quint8(d[0]) : 0);
            break;
        case 65226: // DM1
            addSpan(r, d, 0, 2, cRed, QStringLiteral("故障灯状态"));
            addSpan(r, d, 2, 4, cOrange, QStringLiteral("SPN/FMI/OC"));
            r.summary = QStringLiteral("DM1 当前故障 SPN %1 FMI %2")
                            .arg(u16le(d, 2) | (n > 4 ? (quint32(quint8(d[4])) >> 5) << 16 : 0))
                            .arg(n > 4 ? quint8(d[4]) & 0x1F : 0);
            break;
        default:
            r.summary = QStringLiteral("PGN %1 %2").arg(pgn).arg(pname);
            break;
        }
        return r;
    }

private:
    static QString pgnName(quint32 pgn)
    {
        switch (pgn) {
        case 59904: return QStringLiteral("Request");
        case 60160: return QStringLiteral("TP.DT");
        case 60416: return QStringLiteral("TP.CM");
        case 60928: return QStringLiteral("AddressClaimed");
        case 61443: return QStringLiteral("EEC2");
        case 61444: return QStringLiteral("EEC1");
        case 65226: return QStringLiteral("DM1");
        case 65262: return QStringLiteral("ET1");
        case 65265: return QStringLiteral("CCVS");
        case 65266: return QStringLiteral("LFE");
        default: return QString();
        }
    }
};

} // namespace

QString J1939Plugin::id() const
{
    return QStringLiteral("j1939");
}

QString J1939Plugin::name() const
{
    return QStringLiteral("SAE J1939");
}

QString J1939Plugin::version() const
{
    return QStringLiteral("1.0");
}

QString J1939Plugin::description() const
{
    return QStringLiteral("SAE J1939：优先级、PGN、源/目的地址，解析 EEC1、CCVS、ET1、Request、TP.CM/TP.DT、DM1 等。只解析 29 位扩展帧。");
}

ProtocolDecoder *J1939Plugin::createDecoder()
{
    return new J1939Decoder;
}
