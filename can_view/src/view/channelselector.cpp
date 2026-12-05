#include "channelselector.h"

#include <QSignalBlocker>

ChannelSelector::ChannelSelector(QWidget *parent)
    : QComboBox(parent)
{
    setMinimumWidth(170);
    connect(this, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ChannelSelector::targetChanged);
}

void ChannelSelector::setTargets(const QVector<SendTarget> &targets)
{
    const SendTarget before = current();
    m_targets = targets;
    {
        const QSignalBlocker blocker(this);
        clear();
        for (const SendTarget &t : targets)
            addItem(t.canSend ? t.name : QStringLiteral("%1（未启动）").arg(t.name), t.channel);
        int idx = findData(before.channel);
        // 原来的通道没了：优先选一个能发送的
        if (idx < 0)
            for (int i = 0; i < targets.size() && idx < 0; ++i)
                if (targets[i].canSend)
                    idx = i;
        setCurrentIndex(idx >= 0 ? idx : (count() ? 0 : -1));
    }
    const SendTarget after = current();
    if (after.channel != before.channel || after.canSend != before.canSend || after.fd != before.fd)
        emit targetChanged();
}

SendTarget ChannelSelector::current() const
{
    const int i = currentIndex();
    return i >= 0 && i < m_targets.size() ? m_targets[i] : SendTarget();
}
