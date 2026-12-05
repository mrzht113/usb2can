#include "canopenplugin.h"

#include "canopenpage.h"
#include "canpluginutil.h"

#include <QHash>

namespace {

using namespace CanPluginUtil;

const QColor cBlue = Colors::Blue;
const QColor cOrange = Colors::Orange;
const QColor cGreen = Colors::Green;
const QColor cPurple = Colors::Purple;
const QColor cRed = Colors::Red;
const QColor cTeal = Colors::Teal;
const QColor cGray = Colors::Gray;
const QColor cBrown = Colors::Brown;

QString sdoAbortText(quint32 code)
{
    switch (code) {
    case 0x05030000: return QStringLiteral("翻转位未交替");
    case 0x05040000: return QStringLiteral("SDO 超时");
    case 0x05040001: return QStringLiteral("命令字无效");
    case 0x06010000: return QStringLiteral("不支持的访问");
    case 0x06010001: return QStringLiteral("只写对象，不能读");
    case 0x06010002: return QStringLiteral("只读对象，不能写");
    case 0x06020000: return QStringLiteral("对象字典中不存在该对象");
    case 0x06040041: return QStringLiteral("对象不能映射到 PDO");
    case 0x06060000: return QStringLiteral("硬件错误导致访问失败");
    case 0x06070010: return QStringLiteral("数据类型不匹配，长度不符");
    case 0x06090011: return QStringLiteral("子索引不存在");
    case 0x06090030: return QStringLiteral("数值超出范围");
    case 0x08000000: return QStringLiteral("一般错误");
    case 0x08000020: return QStringLiteral("数据无法传输或保存");
    case 0x08000022: return QStringLiteral("设备状态不允许");
    default: return QStringLiteral("未知中止码");
    }
}

QString nmtStateText(int s)
{
    switch (s) {
    case 0x00: return QStringLiteral("启动(Boot-up)");
    case 0x04: return QStringLiteral("停止");
    case 0x05: return QStringLiteral("运行");
    case 0x7F: return QStringLiteral("预运行");
    default: return QStringLiteral("未知状态 %1").arg(hex(s, 2));
    }
}

QString emcyClassText(quint32 code)
{
    switch (code >> 8) {
    case 0x00: return QStringLiteral("错误复位/无错误");
    case 0x10: return QStringLiteral("通用错误");
    case 0x20: case 0x21: case 0x22: case 0x23: return QStringLiteral("电流");
    case 0x30: case 0x31: case 0x32: case 0x33: return QStringLiteral("电压");
    case 0x40: case 0x41: case 0x42: return QStringLiteral("温度");
    case 0x50: return QStringLiteral("设备硬件");
    case 0x60: case 0x61: case 0x62: case 0x63: return QStringLiteral("设备软件");
    case 0x70: return QStringLiteral("附加模块");
    case 0x80: case 0x81: case 0x82: return QStringLiteral("监控/通信");
    case 0x90: return QStringLiteral("外部错误");
    case 0xF0: return QStringLiteral("附加功能");
    case 0xFF: return QStringLiteral("设备自定义");
    default: return QStringLiteral("其它");
    }
}

class CanOpenDecoder : public ProtocolDecoder
{
public:
    DecodeResult decode(const CanFrame &f) const override
    {
        DecodeResult r;
        if (f.extended)
            return r; // CANopen 只用 11 位标准帧

        r.valid = true;
        const QByteArray &d = f.data;
        const int n = d.size();
        const quint32 fc = f.id & 0x780;
        const int node = int(f.id & 0x7F);
        auto nodeChip = [&] { r.idChips.append({QStringLiteral("节点 %1").arg(node), cTeal}); };

        if (f.id == 0x000) {
            r.idChips.append({QStringLiteral("NMT"), cRed});
            static const QHash<int, QString> cmds = {
                {0x01, QStringLiteral("启动节点")}, {0x02, QStringLiteral("停止节点")},
                {0x80, QStringLiteral("进入预运行")}, {0x81, QStringLiteral("复位节点")},
                {0x82, QStringLiteral("复位通信")}};
            const int cmd = n > 0 ? quint8(d[0]) : -1;
            const int target = n > 1 ? quint8(d[1]) : -1;
            addSpan(r, d, 0, 1, cRed, QStringLiteral("NMT命令"));
            addSpan(r, d, 1, 1, cTeal, QStringLiteral("目标节点"));
            r.summary = QStringLiteral("NMT %1 → %2")
                            .arg(cmds.value(cmd, QStringLiteral("未知命令")),
                                 target == 0 ? QStringLiteral("全部节点") : QStringLiteral("节点 %1").arg(target));
        } else if (f.id == 0x080) {
            r.idChips.append({QStringLiteral("SYNC"), cPurple});
            addSpan(r, d, 0, 1, cPurple, QStringLiteral("计数器"));
            r.summary = n > 0 ? QStringLiteral("同步 计数 %1").arg(quint8(d[0])) : QStringLiteral("同步");
        } else if (fc == 0x080) {
            r.idChips.append({QStringLiteral("EMCY"), cRed});
            nodeChip();
            const quint32 code = u16le(d, 0);
            addSpan(r, d, 0, 2, cRed, QStringLiteral("错误码"));
            addSpan(r, d, 2, 1, cOrange, QStringLiteral("错误寄存器"));
            addSpan(r, d, 3, 5, cGray, QStringLiteral("厂商自定义"));
            r.summary = QStringLiteral("紧急报文 %1 (%2) 错误寄存器 %3")
                            .arg(hex(code, 4), emcyClassText(code), hex(n > 2 ? quint8(d[2]) : 0, 2));
        } else if (f.id == 0x100) {
            r.idChips.append({QStringLiteral("TIME"), cPurple});
            addSpan(r, d, 0, 4, cGreen, QStringLiteral("毫秒"));
            addSpan(r, d, 4, 2, cBlue, QStringLiteral("天数(自1984)"));
            r.summary = QStringLiteral("时间戳 第 %1 天 %2 ms").arg(u16le(d, 4)).arg(u32le(d, 0) & 0x0FFFFFFF);
        } else if (fc >= 0x180 && fc <= 0x500) {
            const int code = int(fc >> 7);
            const int num = (code - 3) / 2 + 1;
            const bool tx = (code - 3) % 2 == 0;
            r.idChips.append({QStringLiteral("%1PDO%2").arg(tx ? QLatin1Char('T') : QLatin1Char('R')).arg(num), tx ? cGreen : cBlue});
            nodeChip();
            addSpan(r, d, 0, n, tx ? cGreen : cBlue, QStringLiteral("过程数据"));
            r.summary = f.remote ? QStringLiteral("%1PDO%2 远程请求").arg(tx ? QLatin1Char('T') : QLatin1Char('R')).arg(num)
                                 : QStringLiteral("%1PDO%2 %3 字节").arg(tx ? QLatin1Char('T') : QLatin1Char('R')).arg(num).arg(n);
        } else if (fc == 0x580 || fc == 0x600) {
            const bool request = fc == 0x600;
            r.idChips.append({request ? QStringLiteral("SDO请求") : QStringLiteral("SDO响应"), request ? cOrange : cBrown});
            nodeChip();
            decodeSdo(r, d, request);
        } else if (fc == 0x700) {
            r.idChips.append({QStringLiteral("心跳"), cGreen});
            nodeChip();
            if (f.remote) {
                r.summary = QStringLiteral("节点守护请求");
            } else if (n > 0) {
                const int state = quint8(d[0]) & 0x7F;
                addSpan(r, d, 0, 1, state == 0x05 ? cGreen : (state == 0x00 ? cBlue : cOrange), QStringLiteral("NMT状态"));
                r.summary = QStringLiteral("心跳 %1").arg(nmtStateText(state));
            }
        } else if (f.id == 0x7E4 || f.id == 0x7E5) {
            const bool master = f.id == 0x7E5;
            r.idChips.append({master ? QStringLiteral("LSS主→从") : QStringLiteral("LSS从→主"), cPurple});
            addSpan(r, d, 0, 1, cPurple, QStringLiteral("LSS命令"));
            addSpan(r, d, 1, n - 1, cBlue, QStringLiteral("参数"));
            r.summary = QStringLiteral("LSS 命令 %1").arg(hex(n > 0 ? quint8(d[0]) : 0, 2));
        } else {
            r.idChips.append({QStringLiteral("未定义"), cGray});
            nodeChip();
            r.summary = QStringLiteral("非 CANopen 预定义连接集");
        }
        r.details.prepend(QStringLiteral("CANopen  功能码 %1  节点 %2").arg(hex(fc >> 7, 1)).arg(node));
        return r;
    }

private:
    static void decodeSdo(DecodeResult &r, const QByteArray &d, bool request)
    {
        const int n = d.size();
        if (n < 1) {
            r.summary = QStringLiteral("SDO 帧长度不足");
            return;
        }
        const quint8 cmd = quint8(d[0]);
        const int cs = cmd >> 5;
        addSpan(r, d, 0, 1, cPurple, QStringLiteral("命令字"));

        auto mux = [&] {
            addSpan(r, d, 1, 2, cOrange, QStringLiteral("索引"));
            addSpan(r, d, 3, 1, cTeal, QStringLiteral("子索引"));
            const int subIndex = n > 3 ? quint8(d[3]) : 0;
            return hex(u16le(d, 1), 4) + QLatin1Char(':') + QString::number(subIndex, 16).rightJustified(2, QLatin1Char('0')).toUpper();
        };
        // 加速传输：e=1 时数据在 4..7，s=1 时 n 表示未用字节数
        auto expedited = [&](const QString &what) {
            const QString m = mux();
            const bool e = cmd & 0x02;
            const bool s = cmd & 0x01;
            if (e) {
                const int len = s ? 4 - ((cmd >> 2) & 0x03) : 4;
                addSpan(r, d, 4, len, cBlue, QStringLiteral("数据"));
                quint32 v = 0;
                for (int i = 0; i < len && 4 + i < n; ++i)
                    v |= quint32(quint8(d[4 + i])) << (8 * i);
                return QStringLiteral("%1 %2 = %3 (%4)").arg(what, m, hex(v, len * 2)).arg(v);
            }
            if (s) {
                addSpan(r, d, 4, 4, cGray, QStringLiteral("数据总长度"));
                return QStringLiteral("%1 %2 分段传输 共 %3 字节").arg(what, m).arg(u32le(d, 4));
            }
            return QStringLiteral("%1 %2 分段传输").arg(what, m);
        };
        auto segment = [&](const QString &what) {
            const int unused = (cmd >> 1) & 0x07;
            addSpan(r, d, 1, 7 - unused, cBlue, QStringLiteral("分段数据"));
            return QStringLiteral("%1 翻转位=%2%3").arg(what).arg((cmd >> 4) & 1).arg((cmd & 1) ? QStringLiteral(" 最后一段") : QString());
        };

        if (cs == 4) {
            const QString m = mux();
            const quint32 code = u32le(d, 4);
            addSpan(r, d, 4, 4, cRed, QStringLiteral("中止码"));
            r.summary = QStringLiteral("SDO 中止 %1 %2 %3").arg(m, hex(code, 8), sdoAbortText(code));
            return;
        }

        if (request) {
            switch (cs) {
            case 1: r.summary = expedited(QStringLiteral("SDO 写")); break;
            case 2: r.summary = QStringLiteral("SDO 读 %1").arg(mux()); break;
            case 0: r.summary = segment(QStringLiteral("SDO 下载分段")); break;
            case 3: r.summary = QStringLiteral("SDO 上传分段请求 翻转位=%1").arg((cmd >> 4) & 1); break;
            case 5: r.summary = QStringLiteral("SDO 块上传请求"); break;
            case 6: r.summary = QStringLiteral("SDO 块下载请求"); break;
            default: r.summary = QStringLiteral("SDO 未知命令字 %1").arg(hex(cmd, 2)); break;
            }
        } else {
            switch (cs) {
            case 3: r.summary = QStringLiteral("SDO 写成功 %1").arg(mux()); break;
            case 2: r.summary = expedited(QStringLiteral("SDO 读响应")); break;
            case 0: r.summary = segment(QStringLiteral("SDO 上传分段")); break;
            case 1: r.summary = QStringLiteral("SDO 下载分段确认 翻转位=%1").arg((cmd >> 4) & 1); break;
            case 5: r.summary = QStringLiteral("SDO 块下载响应"); break;
            case 6: r.summary = QStringLiteral("SDO 块上传响应"); break;
            default: r.summary = QStringLiteral("SDO 未知命令字 %1").arg(hex(cmd, 2)); break;
            }
        }
    }
};

} // namespace

QString CanOpenPlugin::id() const
{
    return QStringLiteral("canopen");
}

QString CanOpenPlugin::name() const
{
    return QStringLiteral("CANopen (CiA 301)");
}

QString CanOpenPlugin::version() const
{
    return QStringLiteral("1.0");
}

QString CanOpenPlugin::description() const
{
    return QStringLiteral("CiA 301 预定义连接集：NMT、SYNC、EMCY、TIME、PDO、SDO（含中止码）、心跳、LSS。只解析 11 位标准帧。");
}

ProtocolDecoder *CanOpenPlugin::createDecoder()
{
    return new CanOpenDecoder;
}

int CanOpenPlugin::idColumnWidth() const
{
    return 240;
}

QWidget *CanOpenPlugin::createConfigPage(QWidget *parent)
{
    return new CanOpenPage(m_host, parent);
}
