#include "myplugin.h"

#include "canpluginutil.h"

namespace {

using namespace CanPluginUtil;

// 解析器：每帧调用一次。只读 frame，不要改插件里的共享状态（界面线程可能在多个视图里同时调用）。
class MyDecoder : public ProtocolDecoder
{
public:
    DecodeResult decode(const CanFrame &f) const override
    {
        DecodeResult r;
        // 示例协议只认标准帧 0x321，别的帧返回 invalid，界面显示“—”
        if (f.extended || f.remote || f.id != 0x321 || f.data.size() < 4)
            return r;

        r.valid = true;
        r.idChips.append({QStringLiteral("示例"), Colors::Blue});
        r.idChips.append({QStringLiteral("计数 %1").arg(u32le(f.data, 0)), Colors::Teal});

        // 数据列里给第 0-3 字节上色，悬停提示会列出每一段
        addSpan(r, f.data, 0, 4, Colors::Green, QStringLiteral("计数器(小端)"));

        r.summary = QStringLiteral("示例帧 计数 = %1").arg(u32le(f.data, 0));
        r.details.prepend(QStringLiteral("示例协议  来自插件 plugins/example"));
        return r;
    }
};

} // namespace

ProtocolDecoder *MyProtocolPlugin::createDecoder()
{
    return new MyDecoder;
}
