#pragma once

#include <QComboBox>
#include <QVector>

// 可以发送的目标通道（主窗口按设备状态生成，发送面板据此选择从哪个通道发）
struct SendTarget
{
    int channel = -1;     // 通道号，与 CanFrame::channel / “源通道”列相同
    QString name;         // 显示名，如“通道 1  U2C v2”
    bool canSend = false; // 已启动且不是只听模式
    bool fd = false;      // 通道工作在 CANFD
};

// 通道下拉框：更新列表时尽量保持原来的选择
class ChannelSelector : public QComboBox
{
    Q_OBJECT
public:
    explicit ChannelSelector(QWidget *parent = nullptr);

    void setTargets(const QVector<SendTarget> &targets);
    // 当前选择的通道；没有通道时 channel = -1
    SendTarget current() const;

signals:
    // 选择变了，或者所选通道的状态（能否发送、是否 CANFD）变了
    void targetChanged();

private:
    QVector<SendTarget> m_targets;
};
