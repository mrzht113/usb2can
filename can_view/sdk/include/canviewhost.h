#pragma once

// 插件访问 CAN 总线的接口。主程序实现 CanViewHost / CanViewBus，通过
// CanViewHostAware::setCanViewHost() 交给插件（插件可选实现这个接口）。
//
// 线程：所有回调都在界面线程；send() 也是界面线程调用。插件不要自己在别的线程收发。

#include "canframe.h"

#include <QObject>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <functional>

class QWidget;

// 一个正在运行的通道（一个设备）。插件通过它发帧、收帧。
class CanViewBus
{
public:
    virtual ~CanViewBus() = default;

    // 显示名，如 "通道 0  U2C v2"
    virtual QString name() const = 0;
    virtual bool isRunning() const = 0;

    // 发一帧；frame.channel 由主程序改写。返回是否进入发送队列。
    virtual bool send(const CanFrame &frame) = 0;

    // 设置收帧回调（只保留一个；传空清除）。主程序在界面线程逐帧调用。
    virtual void setFrameHandler(std::function<void(const CanFrame &)> handler) = 0;

    // 设备时间（微秒），没打开时为 0
    virtual quint64 nowUs() const = 0;
};

// 主程序提供给插件的入口
class CanViewHost
{
public:
    virtual ~CanViewHost() = default;

    // 当前正在运行的通道；没启动的通道不在列表里
    virtual QVector<CanViewBus *> buses() const = 0;

    // 对话框父窗口（插件自己弹窗时用）
    virtual QWidget *dialogParent() = 0;

    // 插件执行长操作（OTA、连续下发）时调用：
    // true 锁住设备/发送/录制等操作，但报文表格照常刷新；false 解锁。
    virtual void setBusy(bool busy, const QString &text = QString()) = 0;

    // 主程序用自己方式打开插件页（当前实现是底部停靠页）。返回 false 表示不支持，
    // 插件页会退回“独立对话框”的方式打开。
    virtual bool openPluginPage(const QString &pluginId)
    {
        Q_UNUSED(pluginId);
        return false;
    }
};

// 插件实现这个接口后，主程序加载时会调用 setCanViewHost()。
// 可以只用解析功能不实现；需要访问总线（如 CANopen 维护/升级）的插件才实现。
class CanViewHostAware
{
public:
    virtual ~CanViewHostAware() = default;
    virtual void setCanViewHost(CanViewHost *host) = 0;
};

#define CANVIEW_HOST_IID "com.usb2can.canview.HostAware/1.0"
Q_DECLARE_INTERFACE(CanViewHostAware, CANVIEW_HOST_IID)
