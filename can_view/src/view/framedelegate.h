#pragma once

#include <QStyledItemDelegate>

class FrameTableModel;
class QSortFilterProxyModel;

// 按协议解析结果绘制帧ID后的彩色标签和分段着色的数据字节
class FrameDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    FrameDelegate(FrameTableModel *model, QSortFilterProxyModel *proxy, QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    FrameTableModel *m_model;
    QSortFilterProxyModel *m_proxy;
};
