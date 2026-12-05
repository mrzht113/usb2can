#pragma once

#include "canframe.h"

#include <QColor>
#include <QString>
#include <QVector>

// 自定义高亮规则：ID/掩码 + 数据匹配（?? 为通配），命中后整行标色
struct HighlightRule
{
    bool enabled = true;
    QString name;
    quint32 id = 0;
    quint32 mask = 0x1FFFFFFF; // 0 表示任意 ID
    int frameType = 0;         // 0 任意 / 1 标准帧 / 2 扩展帧
    QString dataPattern;       // 如 "2B 40 60 ??"，每个半字节可用 ? 或 X 通配
    QColor color = QColor(0xFF, 0xF1, 0xB0);

    // dataPattern 修改后调用，预先解析成值和掩码
    bool compile();
    bool matches(const CanFrame &f) const;

private:
    QByteArray m_value;
    QByteArray m_mask;
};

struct ProtocolConfig
{
    QString protocol; // 协议插件 id，空表示不解析（如 "canopen"）
    QVector<HighlightRule> rules;

    void load();
    void save() const;
    const HighlightRule *match(const CanFrame &f) const;
};
