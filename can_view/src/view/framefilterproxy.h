#pragma once

#include <QSortFilterProxyModel>
#include <QVector>

class FrameTableModel;

// 显示过滤：按帧ID（如 "123, 200-2FF"）与方向过滤
class FrameFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    enum Direction { AllDir, RxOnly, TxOnly };

    explicit FrameFilterProxy(QObject *parent = nullptr);

    // 返回 false 表示 ID 表达式格式错误
    bool setIdFilter(const QString &text);
    void setDirection(Direction dir);
    bool isActive() const { return !m_ranges.isEmpty() || m_dir != AllDir; }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    struct Range
    {
        quint32 lo;
        quint32 hi;
    };

    QVector<Range> m_ranges;
    Direction m_dir = AllDir;
};
