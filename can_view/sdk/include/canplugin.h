#pragma once

// CAN View 协议插件 SDK —— 主程序与插件之间唯一的接口定义。
//
// 第三方开发插件只需要：
//   1. 包含本目录的 canframe.h / canplugin.h / canpluginutil.h；
//   2. 写一个 QObject 子类，同时实现 CanViewProtocolPlugin，并加
//      Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID) 和 Q_INTERFACES(CanViewProtocolPlugin)；
//   3. 编译成 DLL，放到 can_view.exe 旁边的 plugins/ 目录。
//
// 主程序通过 QPluginLoader 加载，按 IID 匹配接口。插件与主程序必须用同一套
// Qt 版本和编译器（Windows 下 MinGW 的 DLL 不能和 MSVC 混用）。

#include "canframe.h"

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>

class QWidget;

// 接口版本。做破坏性改动（改虚函数顺序 / 改结构体字段）时同时改这里和 IID，
// 旧插件会因 IID 不匹配被拒绝加载，而不是以错误的内存布局运行。
#define CANVIEW_PLUGIN_API_VERSION 1
#define CANVIEW_PLUGIN_IID "com.usb2can.canview.ProtocolPlugin/1.0"

// 帧ID后面显示的彩色标签，如 [SDO请求] [节点 1]
struct IdChip
{
    QString text;
    QColor color;
};

// 数据区中一段连续字节的高亮
struct ByteSpan
{
    int start = 0;
    int len = 0;
    QColor color;
    QString label;
};

struct DecodeResult
{
    bool valid = false;         // 帧符合该协议的格式
    QVector<IdChip> idChips;
    QVector<ByteSpan> dataSpans;
    QString summary;            // “协议解析”列
    QStringList details;        // 悬停提示

    const ByteSpan *spanAt(int byte) const
    {
        for (const ByteSpan &s : dataSpans)
            if (byte >= s.start && byte < s.start + s.len)
                return &s;
        return nullptr;
    }
};

// 一个协议解析器。decode() 由界面线程调用，实现要可重入、不能改动共享状态。
class ProtocolDecoder
{
public:
    virtual ~ProtocolDecoder() = default;
    virtual DecodeResult decode(const CanFrame &frame) const = 0;
};

// 插件入口接口。由插件实现，主程序通过 qobject_cast 取得。
class CanViewProtocolPlugin
{
public:
    virtual ~CanViewProtocolPlugin() = default;

    // 稳定标识，用于保存配置（改了旧配置就失效）。建议全小写，如 "canopen"。
    virtual QString id() const = 0;
    // 显示在“协议”下拉框里的名字，如 "CANopen (CiA 301)"
    virtual QString name() const = 0;
    // 插件版本，如 "1.0"
    virtual QString version() const = 0;
    // 协议配置对话框里的一行说明，可为空
    virtual QString description() const = 0;

    // 每调用一次返回一个新的解析器，所有权交给主程序（主程序用 unique_ptr 释放）。
    // 解析器可以无状态；有状态的要自己保证只被界面线程使用。
    virtual ProtocolDecoder *createDecoder() = 0;

    // “帧ID”列的建议宽度（像素）：协议标签多就宽一些。默认 430。
    virtual int idColumnWidth() const { return 430; }

    // 插件是否有自己的配置页。返回 true 时主程序会提供“插件设置…”按钮。
    virtual bool hasConfigPage() const { return false; }
    // 创建配置页（作为普通 QWidget 嵌进对话框，不要自己 show）。parent 由主程序负责释放。
    virtual QWidget *createConfigPage(QWidget *parent) { Q_UNUSED(parent); return nullptr; }
};

// Qt 的接口声明：IID 必须与 Q_PLUGIN_METADATA 中一致，否则 qobject_cast 失败。
#define CanViewProtocolPlugin_iid CANVIEW_PLUGIN_IID
Q_DECLARE_INTERFACE(CanViewProtocolPlugin, CANVIEW_PLUGIN_IID)
